#include "page_wled.h"

#include "esp_err.h"
#include "esp_log.h"
#include "i18n.h"
#include "lv_port.h"
#include "page_style.h"
#include "view_data_types.h"
#include "view_event.h"
#include "wled_presets.h"
#include "wled_protocol.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "page_wled";

struct preset_def {
    uint8_t      id;
    enum i18n_id title_id;
    enum i18n_id subtitle_id;
    uint32_t     color;
};

static const struct preset_def k_presets[] = {
#define X(id, title_id, subtitle_id, color) {id, title_id, subtitle_id, color},
    WLED_PRESET_LIST(X)
#undef X
};

#define PRESET_COUNT (sizeof(k_presets) / sizeof(k_presets[0]))
#define PRESET_COLS  3

static const int32_t k_preset_cols[] = {
    LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST,
};

static const int32_t k_preset_rows[] = {
    LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST,
};

_Static_assert(PRESET_COUNT <= PRESET_COLS * 2, "preset grid has six cells");

typedef struct {
    lv_obj_t *root;
    lv_obj_t *title_lbl;
    lv_obj_t *link_dot;
    lv_obj_t *link_lbl;
    lv_obj_t *power_sw;
    lv_obj_t *bri_title_lbl;
    lv_obj_t *slider;
    lv_obj_t *bri_lbl;
    lv_obj_t *preset_btn[PRESET_COUNT];
    lv_obj_t *preset_title_lbl[PRESET_COUNT];
    lv_obj_t *preset_sub_lbl[PRESET_COUNT];
} wled_ui_t;

static wled_ui_t s_ui;
static struct view_data_wled_state s_state; /* guarded by the LVGL lock */
static struct wled_throttle s_throttle;
static bool s_subscribed = false;

static void post_cmd(enum wled_cmd_kind kind, uint8_t value)
{
    struct view_data_wled_cmd cmd = {.kind = (uint8_t)kind, .value = value};
    view_event_delivery_t delivery =
        view_event_post_command(VIEW_EVENT_WLED_CMD, &cmd, sizeof(cmd));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED) {
        ESP_LOGW(TAG, "cmd %u rejected (delivery=%d)", (unsigned)kind, (int)delivery);
    }
}

static void show_brightness(int32_t bri)
{
    if (bri <= 0) {
        lv_label_set_text_static(s_ui.bri_lbl, i18n_str(I18N_WLED_OFF));
    } else {
        /* Round up so the dimmest level never reads as 0 %. */
        lv_label_set_text_fmt(s_ui.bri_lbl, "%d%%", (int)((bri * 100 + 254) / 255));
    }
}

static void refresh_static_texts_locked(void)
{
    if (s_ui.root == NULL) {
        return;
    }
    if (s_ui.title_lbl != NULL) {
        lv_label_set_text(s_ui.title_lbl, i18n_str(I18N_WLED_TITLE));
    }
    if (s_ui.bri_title_lbl != NULL) {
        lv_label_set_text(s_ui.bri_title_lbl, i18n_str(I18N_WLED_BRIGHTNESS));
    }
    for (size_t i = 0; i < PRESET_COUNT; i++) {
        if (s_ui.preset_title_lbl[i] != NULL) {
            lv_label_set_text(s_ui.preset_title_lbl[i], i18n_str(k_presets[i].title_id));
        }
        if (s_ui.preset_sub_lbl[i] != NULL) {
            lv_label_set_text(s_ui.preset_sub_lbl[i], i18n_str(k_presets[i].subtitle_id));
        }
    }
}

static void apply_state_locked(void)
{
    if (s_ui.root == NULL) {
        return;
    }

    uint32_t dot = UI_COLOR_TEXT_MUTED;
    const char *text = i18n_str(I18N_WLED_WAITING);
    switch (s_state.link) {
        case WLED_LINK_BROKER_OFFLINE:
            dot = 0xE53935;
            text = i18n_str(I18N_WLED_BROKER_OFFLINE);
            break;
        case WLED_LINK_STRIP_OFFLINE:
            dot = 0xE53935;
            text = i18n_str(I18N_WLED_STRIP_OFFLINE);
            break;
        case WLED_LINK_ONLINE:
            dot = 0x43A047;
            text = i18n_str(I18N_WLED_ONLINE);
            break;
        default:
            break;
    }
    lv_obj_set_style_bg_color(
        s_ui.link_dot, lv_color_hex(dot), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_label_set_text_static(s_ui.link_lbl, text);

    bool on = s_state.known && s_state.on;
    lv_obj_set_state(s_ui.power_sw, LV_STATE_CHECKED, on);

    /* Never move the knob under the visitor's finger. */
    if (!lv_obj_has_state(s_ui.slider, LV_STATE_PRESSED)) {
        lv_slider_set_value(s_ui.slider, on ? s_state.bri : 0, LV_ANIM_OFF);
        if (!s_state.known || (on && s_state.bri == 0)) {
            lv_label_set_text_static(s_ui.bri_lbl, "--");
        } else {
            show_brightness(on ? s_state.bri : 0);
        }
    }

    for (size_t i = 0; i < PRESET_COUNT; i++) {
        lv_obj_set_state(
            s_ui.preset_btn[i], LV_STATE_CHECKED,
            on && s_state.preset == k_presets[i].id);
    }
}

static void on_power_changed(lv_event_t *e)
{
    post_cmd(WLED_CMD_POWER,
             lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED) ? 1 : 0);
}

static void on_preset_clicked(lv_event_t *e)
{
    const struct preset_def *preset = lv_event_get_user_data(e);
    post_cmd(WLED_CMD_PRESET, preset->id);
}

/*
 * Dragging emits VALUE_CHANGED every frame. The throttle keeps the newest value
 * and PRESSING (sent on every input poll) drains it at most every
 * WLED_BRI_THROTTLE_MS; releasing always sends the final value.
 */
static void on_slider_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    uint8_t value = 0;

    if (code == LV_EVENT_VALUE_CHANGED) {
        int32_t bri = lv_slider_get_value(s_ui.slider);
        show_brightness(bri);
        wled_throttle_set(&s_throttle, (uint8_t)bri);
    } else if (code == LV_EVENT_PRESSING) {
        if (wled_throttle_poll(&s_throttle, lv_tick_get(), &value)) {
            post_cmd(WLED_CMD_BRIGHTNESS, value);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (wled_throttle_flush(&s_throttle, lv_tick_get(), &value)) {
            post_cmd(WLED_CMD_BRIGHTNESS, value);
        } else {
            apply_state_locked(); /* catch up on reports skipped while pressed */
        }
    }
}

static void on_root_delete(lv_event_t *e)
{
    (void)e;
    memset(&s_ui, 0, sizeof(s_ui));
}

static lv_obj_t *create_row_card(lv_obj_t *parent, int32_t height)
{
    lv_obj_t *card = page_create_card(parent, false);
    lv_obj_set_size(card, lv_pct(100), height);
    lv_obj_set_style_pad_ver(card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(card, 18, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(card, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return card;
}

static lv_obj_t *create_dot(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(dot, 14, 14);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
    return dot;
}

static void create_power_card(lv_obj_t *content)
{
    lv_obj_t *card = create_row_card(content, 66);

    s_ui.link_dot = create_dot(card, UI_COLOR_TEXT_MUTED);
    s_ui.link_lbl = page_create_label(
        card, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_set_flex_grow(s_ui.link_lbl, 1);

    s_ui.power_sw = lv_switch_create(card);
    lv_obj_set_size(s_ui.power_sw, 84, 42);
    lv_obj_set_ext_click_area(s_ui.power_sw, 12);
    lv_obj_set_style_bg_color(
        s_ui.power_sw, lv_color_hex(UI_COLOR_TRACK_MUTED), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(
        s_ui.power_sw, lv_color_hex(UI_COLOR_ACCENT_GREEN),
        LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_ui.power_sw, on_power_changed, LV_EVENT_VALUE_CHANGED, NULL);
}

static void create_brightness_card(lv_obj_t *content)
{
    lv_obj_t *card = create_row_card(content, 76);
    lv_obj_set_style_pad_column(card, 18, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.bri_title_lbl = page_create_label(
        card, i18n_str(I18N_WLED_BRIGHTNESS), UI_FONT_ZH_BODY,
        lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    s_ui.slider = lv_slider_create(card);
    lv_slider_set_range(s_ui.slider, 0, 255);
    lv_obj_set_height(s_ui.slider, 18);
    lv_obj_set_flex_grow(s_ui.slider, 1);
    lv_obj_set_ext_click_area(s_ui.slider, 22);
    lv_obj_set_style_bg_color(
        s_ui.slider, lv_color_hex(UI_COLOR_TRACK_MUTED), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(s_ui.slider, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(
        s_ui.slider, lv_color_hex(UI_COLOR_TEMP), LV_PART_INDICATOR | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(
        s_ui.slider, lv_color_hex(UI_COLOR_TEXT_PRIMARY), LV_PART_KNOB | LV_STATE_DEFAULT);
    lv_obj_add_event_cb(s_ui.slider, on_slider_event, LV_EVENT_ALL, NULL);

    s_ui.bri_lbl = page_create_label(
        card, "--", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_set_width(s_ui.bri_lbl, 52);
    lv_obj_set_style_text_align(
        s_ui.bri_lbl, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN | LV_STATE_DEFAULT);
}

static void create_preset_grid(lv_obj_t *content)
{
    lv_obj_t *grid = lv_obj_create(content);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(grid, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(grid, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(grid, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_width(grid, lv_pct(100));
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_set_grid_dsc_array(grid, k_preset_cols, k_preset_rows);

    for (size_t i = 0; i < PRESET_COUNT; i++) {
        const struct preset_def *preset = &k_presets[i];
        lv_obj_t *btn = page_create_card(grid, false);
        lv_obj_set_grid_cell(
            btn, LV_GRID_ALIGN_STRETCH, (int32_t)(i % PRESET_COLS), 1,
            LV_GRID_ALIGN_STRETCH, (int32_t)(i / PRESET_COLS), 1);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(
            btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(btn, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_row(btn, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(
            btn, lv_color_hex(UI_COLOR_TRACK_MUTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_border_color(
            btn, lv_color_hex(preset->color), LV_PART_MAIN | LV_STATE_CHECKED);
        lv_obj_set_style_border_width(btn, 3, LV_PART_MAIN | LV_STATE_CHECKED);

        (void)create_dot(btn, preset->color);
        s_ui.preset_title_lbl[i] = page_create_label(
            btn, i18n_str(preset->title_id), UI_FONT_ZH_TITLE,
            lv_color_hex(UI_COLOR_TEXT_PRIMARY));
        s_ui.preset_sub_lbl[i] = page_create_label(
            btn, i18n_str(preset->subtitle_id), UI_FONT_ZH_BODY,
            lv_color_hex(UI_COLOR_TEXT_MUTED));
        lv_obj_add_event_cb(btn, on_preset_clicked, LV_EVENT_CLICKED, (void *)preset);
        s_ui.preset_btn[i] = btn;
    }
}

void page_wled_create(lv_obj_t *tile)
{
    if (tile == NULL) {
        ESP_LOGE(TAG, "wled tile is NULL");
        return;
    }

    memset(&s_ui, 0, sizeof(s_ui));
    memset(&s_throttle, 0, sizeof(s_throttle));

    lv_obj_t *content = page_create_shell(tile, i18n_str(I18N_WLED_TITLE));
    if (content == NULL) {
        return;
    }
    lv_obj_t *header = lv_obj_get_child(lv_obj_get_parent(content), 0);
    s_ui.title_lbl = lv_obj_get_child(header, 0);
    lv_obj_set_style_text_font(
        s_ui.title_lbl, UI_FONT_ZH_TITLE, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(content, 18, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(content, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_event_cb(content, on_root_delete, LV_EVENT_DELETE, NULL);

    create_power_card(content);
    create_brightness_card(content);
    create_preset_grid(content);
    s_ui.root = content;

    apply_state_locked();
}

static void on_wled_state(void *context, enum view_event_id id, const void *payload)
{
    (void)context;
    if (id != VIEW_EVENT_WLED_STATE || payload == NULL) {
        return;
    }
    lv_port_sem_take();
    s_state = *(const struct view_data_wled_state *)payload;
    apply_state_locked();
    lv_port_sem_give();
}

static void on_lang_changed(void *context, enum view_event_id id, const void *payload)
{
    (void)context;
    (void)payload;
    if (id != VIEW_EVENT_LANG_CHANGED) {
        return;
    }
    lv_port_sem_take();
    refresh_static_texts_locked();
    apply_state_locked();
    lv_port_sem_give();
}

void page_wled_subscribe(void)
{
    if (s_subscribed) {
        return;
    }
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_WLED_STATE, on_wled_state, NULL) ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_LANG_CHANGED, on_lang_changed, NULL) ? ESP_OK : ESP_FAIL);
    s_subscribed = true;
}
