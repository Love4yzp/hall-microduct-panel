#include "page_showroom.h"

#include "esp_err.h"
#include "esp_log.h"
#include "lv_port.h"
#include "page_style.h"
#include "showroom_protocol.h"
#include "showroom_store.h"
#include "view_data_types.h"
#include "view_event.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "page_showroom";

#define SHOWROOM_COLOR_OK       0x43A047
#define SHOWROOM_COLOR_FAIL     0xE53935
#define SHOWROOM_COLOR_WARN     0xFB8C00
#define SHOWROOM_COLOR_INFO     0x29B6F6
#define SHOWROOM_COLOR_MUTED    0x616161
#define SHOWROOM_COLOR_CARD_ALT 0x1E2329
#define SHOWROOM_COLOR_ABORT_BG 0xB71C1C
#define SHOWROOM_ABORT_HOLD_MS  2000U
#define SHOWROOM_MAX_STAGE_DOTS 6

/*
 * What each inspection zone means to a visitor. Modes the runner adds later
 * still work: they fall back to the runner's own label.
 */
typedef struct {
    const char *mode;
    const char *title;
    const char *guide;
    const char *run_hint; /* shown while running when the visitor must act */
} zone_text_t;

static const zone_text_t k_zone_texts[] = {
    {"light", "灯光检测", "自动点亮白灯，由相机 A 识别", NULL},
    {"motion", "动作检测", "用手柄让鸭子站立、坐下",
     "请用手柄操作，鸭子需在相机 B 画面内"},
};

/* One READY row per zone. */
typedef struct {
    lv_obj_t *card;
    lv_obj_t *title_lbl;
    lv_obj_t *guide_lbl;
    lv_obj_t *status_lbl;
    lv_obj_t *start_btn;
    char mode[24];
    enum showroom_result_kind last_result; /* survives leaving RESULT */
} zone_row_t;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *notice_bar;
    lv_obj_t *notice_lbl;

    /* State views */
    lv_obj_t *view_idle;
    lv_obj_t *view_preflight;
    lv_obj_t *view_ready;
    lv_obj_t *view_running;
    lv_obj_t *view_aborting;
    lv_obj_t *view_result;
    lv_obj_t *view_locked;

    /* IDLE widgets */
    lv_obj_t *idle_meta_lbl;
    lv_obj_t *idle_cells[5];
    lv_obj_t *idle_dots[5];
    lv_obj_t *idle_msgs[5];
    lv_obj_t *idle_err_card;
    lv_obj_t *idle_err_lbl;

    /* PREFLIGHT widgets */
    lv_obj_t *pf_duck_lbl;

    /* READY widgets */
    lv_obj_t *ready_meta_lbl;
    zone_row_t zones[SHOWROOM_MAX_MODES];

    /* RUNNING widgets */
    lv_obj_t *run_dots[SHOWROOM_MAX_STAGE_DOTS];
    lv_obj_t *run_stage_icon_lbl;
    lv_obj_t *run_stage_lbl;
    lv_obj_t *run_step_lbl;
    lv_obj_t *run_step_meta_lbl;
    lv_obj_t *run_say_lbl;
    lv_obj_t *run_hint_lbl;
    lv_obj_t *run_timer_lbl;
    lv_obj_t *run_counts_lbl;
    lv_obj_t *run_abort_btn;
    lv_obj_t *run_abort_bar;
    lv_obj_t *run_abort_lbl;

    /* RESULT widgets */
    lv_obj_t *res_banner;
    lv_obj_t *res_badge_lbl;
    lv_obj_t *res_counts_lbl;
    lv_obj_t *res_failed_list;
    lv_obj_t *res_retry_btn;
    lv_obj_t *res_reset_btn;

    /* LOCKED widgets */
    lv_obj_t *locked_err_lbl;
    lv_obj_t *locked_meta_lbl;

    /* Offline overlay */
    lv_obj_t *offline_overlay;
} showroom_ui_t;

static showroom_ui_t s_ui;
static bool s_subscribed = false;
static char s_last_result_mode[24] = "";
static bool s_retry_allowed = false;
static enum showroom_state_kind s_last_state = SHOWROOM_STATE_UNKNOWN;
static uint32_t s_last_failed_hash = 0;

/* Long-press abort state (2 seconds) */
static lv_timer_t *s_abort_timer = NULL;
static uint32_t s_abort_press_tick = 0;
static bool s_abort_fired = false;

static void set_pane_visible(lv_obj_t *pane, bool visible)
{
    if (pane == NULL) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(pane, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(pane, LV_OBJ_FLAG_HIDDEN);
    }
}

static void style_clear_box(lv_obj_t *obj)
{
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(obj, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(obj, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
}

static lv_obj_t *create_action_btn(
    lv_obj_t *parent,
    const char *text,
    uint32_t bg_hex,
    const lv_font_t *font,
    int32_t height,
    lv_obj_t **out_lbl)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_height(btn, height);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x3A3F45), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_radius(btn, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *lbl = page_create_label(
        btn, text, font, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_center(lbl);
    if (out_lbl != NULL) {
        *out_lbl = lbl;
    }
    return btn;
}

static void post_showroom_cmd(enum showroom_cmd_kind kind, const char *mode, bool on)
{
    struct view_data_showroom_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)kind;
    if (mode != NULL) {
        snprintf(cmd.mode, sizeof(cmd.mode), "%s", mode);
    }
    cmd.on = on;
    view_event_delivery_t delivery =
        view_event_post_command(VIEW_EVENT_SHOWROOM_CMD, &cmd, sizeof(cmd));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED) {
        ESP_LOGW(TAG, "showroom cmd %u rejected (delivery=%d)", (unsigned)kind, (int)delivery);
    }
}

static const char *stage_icon_for_key(const char *stage_key)
{
    if (stage_key == NULL || stage_key[0] == '\0') {
        return LV_SYMBOL_BULLET;
    }
    if (strcmp(stage_key, "prepare") == 0) {
        return LV_SYMBOL_SETTINGS;
    }
    if (strncmp(stage_key, "led", 3) == 0 || strncmp(stage_key, "light", 5) == 0) {
        return LV_SYMBOL_EYE_OPEN;
    }
    if (strcmp(stage_key, "motion") == 0) {
        return LV_SYMBOL_REFRESH;
    }
    if (strcmp(stage_key, "stand") == 0) {
        return LV_SYMBOL_UP;
    }
    if (strcmp(stage_key, "sit") == 0) {
        return LV_SYMBOL_DOWN;
    }
    return LV_SYMBOL_BULLET;
}

static const zone_text_t *zone_text_for_mode(const char *mode)
{
    for (size_t i = 0; i < sizeof(k_zone_texts) / sizeof(k_zone_texts[0]); i++) {
        if (strcmp(k_zone_texts[i].mode, mode) == 0) {
            return &k_zone_texts[i];
        }
    }
    return NULL;
}

/* Visitor-facing text for the reason codes of an unfinished motion round. */
static const char *reason_text(const char *reason)
{
    if (strcmp(reason, "VISITOR_TIMEOUT") == 0) {
        return "未在时限内完成动作";
    }
    if (strcmp(reason, "DUCK_NOT_VISIBLE") == 0) {
        return "画面里看不到鸭子";
    }
    return reason;
}

static void abort_timer_stop(void)
{
    if (s_abort_timer != NULL) {
        lv_timer_delete(s_abort_timer);
        s_abort_timer = NULL;
    }
    if (s_ui.run_abort_bar != NULL) {
        lv_bar_set_value(s_ui.run_abort_bar, 0, LV_ANIM_OFF);
    }
    if (s_ui.run_abort_lbl != NULL) {
        lv_label_set_text(s_ui.run_abort_lbl, "长按中止");
    }
}

static void abort_hold_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    uint32_t elapsed = lv_tick_elaps(s_abort_press_tick);
    int32_t pct = (int32_t)((elapsed * 100U) / SHOWROOM_ABORT_HOLD_MS);
    if (pct > 100) {
        pct = 100;
    }
    if (s_ui.run_abort_bar != NULL) {
        lv_bar_set_value(s_ui.run_abort_bar, pct, LV_ANIM_OFF);
    }
    if (elapsed >= SHOWROOM_ABORT_HOLD_MS && !s_abort_fired) {
        s_abort_fired = true;
        abort_timer_stop();
        post_showroom_cmd(SHOWROOM_CMD_ABORT, NULL, false);
    }
}

static void on_abort_btn_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_abort_press_tick = lv_tick_get();
        s_abort_fired = false;
        if (s_ui.run_abort_lbl != NULL) {
            lv_label_set_text(s_ui.run_abort_lbl, "继续按住...");
        }
        if (s_abort_timer == NULL) {
            s_abort_timer = lv_timer_create(abort_hold_timer_cb, 50, NULL);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        abort_timer_stop();
    }
}

static void on_preflight_clicked(lv_event_t *e)
{
    (void)e;
    post_showroom_cmd(SHOWROOM_CMD_PREFLIGHT, NULL, false);
}

static void on_zone_start_clicked(lv_event_t *e)
{
    const zone_row_t *zone = lv_event_get_user_data(e);
    if (s_last_state != SHOWROOM_STATE_READY || zone->mode[0] == '\0') {
        return;
    }
    post_showroom_cmd(SHOWROOM_CMD_START, zone->mode, false);
}

static void on_retry_clicked(lv_event_t *e)
{
    (void)e;
    if (!s_retry_allowed || s_last_result_mode[0] == '\0') {
        return;
    }
    post_showroom_cmd(SHOWROOM_CMD_START, s_last_result_mode, false);
}

static void on_reset_clicked(lv_event_t *e)
{
    (void)e;
    post_showroom_cmd(SHOWROOM_CMD_RESET, NULL, false);
}

static void on_root_delete(lv_event_t *e)
{
    (void)e;
    abort_timer_stop();
    memset(&s_ui, 0, sizeof(s_ui));
}

/* ── View builders ───────────────────────────────────────────────────────── */

static lv_obj_t *create_state_pane(lv_obj_t *parent)
{
    lv_obj_t *pane = lv_obj_create(parent);
    style_clear_box(pane);
    lv_obj_set_width(pane, lv_pct(100));
    lv_obj_set_flex_grow(pane, 1);
    lv_obj_set_flex_flow(pane, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pane, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(pane, LV_OBJ_FLAG_HIDDEN);
    return pane;
}

static void build_idle_view(lv_obj_t *parent)
{
    static const char *const k_pf_names[5] = {
        "鸭子", "脚本", "相机A", "相机B", "灯箱",
    };

    s_ui.view_idle = create_state_pane(parent);

    s_ui.idle_meta_lbl = page_create_label(
        s_ui.view_idle, "待机 · 等待自检", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_obj_set_width(s_ui.idle_meta_lbl, lv_pct(100));

    /* Flex wrap reflows when a self-check item is absent, leaving no hole. */
    lv_obj_t *grid = lv_obj_create(s_ui.view_idle);
    style_clear_box(grid);
    lv_obj_set_width(grid, lv_pct(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(grid, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    for (int i = 0; i < 5; i++) {
        lv_obj_t *cell = page_create_card(grid, false);
        lv_obj_set_style_min_width(cell, lv_pct(45), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_height(cell, 44);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_set_style_pad_ver(cell, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_hor(cell, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(
            cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(cell, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
        s_ui.idle_cells[i] = cell;

        lv_obj_t *dot = lv_obj_create(cell);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 14, 14);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(dot, lv_color_hex(SHOWROOM_COLOR_MUTED), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
        s_ui.idle_dots[i] = dot;

        (void)page_create_label(
            cell, k_pf_names[i], UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));

        lv_obj_t *msg = page_create_label(
            cell, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
        lv_obj_set_flex_grow(msg, 1);
        lv_label_set_long_mode(msg, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN | LV_STATE_DEFAULT);
        s_ui.idle_msgs[i] = msg;
    }

    s_ui.idle_err_card = page_create_card(s_ui.view_idle, false);
    lv_obj_set_width(s_ui.idle_err_card, lv_pct(100));
    lv_obj_set_height(s_ui.idle_err_card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_ui.idle_err_card, lv_color_hex(0x3B1A1A), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(s_ui.idle_err_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.idle_err_card, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.idle_err_lbl = page_create_label(
        s_ui.idle_err_card, "", UI_FONT_ZH_BODY, lv_color_hex(0xFFCDD2));
    lv_obj_set_width(s_ui.idle_err_lbl, lv_pct(100));
    lv_label_set_long_mode(s_ui.idle_err_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(s_ui.idle_err_card, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *spacer = lv_obj_create(s_ui.view_idle);
    style_clear_box(spacer);
    lv_obj_set_width(spacer, lv_pct(100));
    lv_obj_set_flex_grow(spacer, 1);

    lv_obj_t *btn = create_action_btn(
        s_ui.view_idle, "重新自检", SHOWROOM_COLOR_INFO, UI_FONT_ZH_TITLE, 58, NULL);
    lv_obj_set_width(btn, lv_pct(100));
    lv_obj_add_event_cb(btn, on_preflight_clicked, LV_EVENT_CLICKED, NULL);
}

static void build_preflight_view(lv_obj_t *parent)
{
    s_ui.view_preflight = create_state_pane(parent);

    lv_obj_t *card = page_create_card(s_ui.view_preflight, false);
    lv_obj_set_size(card, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 16, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *sp = lv_spinner_create(card);
    lv_spinner_set_anim_params(sp, 1000, 220);
    lv_obj_set_size(sp, 76, 76);
    lv_obj_set_style_arc_color(sp, lv_color_hex(SHOWROOM_COLOR_INFO), LV_PART_INDICATOR);

    (void)page_create_label(
        card, "正在自检…", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    (void)page_create_label(
        card, "检查鸭子连接、相机与灯箱", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    s_ui.pf_duck_lbl = page_create_label(
        card, "", UI_FONT_ZH_BODY, lv_color_hex(SHOWROOM_COLOR_INFO));
}

static void build_zone_row(lv_obj_t *parent, zone_row_t *zone)
{
    zone->card = page_create_card(parent, false);
    lv_obj_set_width(zone->card, lv_pct(100));
    lv_obj_set_flex_grow(zone->card, 1);
    lv_obj_set_style_pad_ver(zone->card, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(zone->card, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(zone->card, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(zone->card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        zone->card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *text_col = lv_obj_create(zone->card);
    style_clear_box(text_col);
    lv_obj_set_flex_grow(text_col, 1);
    lv_obj_set_height(text_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(text_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text_col, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    zone->title_lbl = page_create_label(
        text_col, "", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    zone->guide_lbl = page_create_label(
        text_col, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    zone->status_lbl = page_create_label(
        text_col, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_obj_t *const wrapped[] = {zone->title_lbl, zone->guide_lbl, zone->status_lbl};
    for (size_t i = 0; i < sizeof(wrapped) / sizeof(wrapped[0]); i++) {
        lv_obj_set_width(wrapped[i], lv_pct(100));
        lv_label_set_long_mode(wrapped[i], LV_LABEL_LONG_WRAP);
    }

    zone->start_btn = create_action_btn(
        zone->card, "开始", SHOWROOM_COLOR_OK, UI_FONT_ZH_TITLE, 84, NULL);
    lv_obj_set_width(zone->start_btn, 112);
    lv_obj_add_event_cb(
        zone->start_btn, on_zone_start_clicked, LV_EVENT_CLICKED, zone);
    lv_obj_add_flag(zone->card, LV_OBJ_FLAG_HIDDEN);
}

static void build_ready_view(lv_obj_t *parent)
{
    s_ui.view_ready = create_state_pane(parent);

    s_ui.ready_meta_lbl = page_create_label(
        s_ui.view_ready, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_obj_set_width(s_ui.ready_meta_lbl, lv_pct(100));

    for (size_t i = 0; i < SHOWROOM_MAX_MODES; i++) {
        build_zone_row(s_ui.view_ready, &s_ui.zones[i]);
    }
}

static void apply_zone_row(
    zone_row_t *zone, const struct showroom_mode_info *mode,
    const struct showroom_snapshot *snap)
{
    if (strcmp(zone->mode, mode->key) != 0) {
        snprintf(zone->mode, sizeof(zone->mode), "%s", mode->key);
        zone->last_result = SHOWROOM_RESULT_NONE;
    }
    if (snap->has_result && snap->result_kind != SHOWROOM_RESULT_ABORTED &&
        strcmp(snap->result_mode, mode->key) == 0) {
        zone->last_result = snap->result_kind;
    }

    const zone_text_t *text = zone_text_for_mode(mode->key);
    lv_label_set_text(
        zone->title_lbl,
        text != NULL ? text->title : (mode->label[0] ? mode->label : mode->key));
    set_pane_visible(zone->guide_lbl, text != NULL);
    if (text != NULL) {
        lv_label_set_text(zone->guide_lbl, text->guide);
    }

    char status[96];
    uint32_t color = UI_COLOR_TEXT_MUTED;
    if (!mode->ok) {
        color = 0xFF8A80;
        snprintf(status, sizeof(status), "不可用%s%s",
                 mode->msg[0] ? "：" : "", mode->msg);
    } else if (zone->last_result == SHOWROOM_RESULT_PASS) {
        color = 0x81C784;
        snprintf(status, sizeof(status), "上次结果：PASS");
    } else if (zone->last_result == SHOWROOM_RESULT_FAIL) {
        color = 0xFF8A80;
        snprintf(status, sizeof(status), "上次结果：FAIL");
    } else if (zone->last_result == SHOWROOM_RESULT_INCOMPLETE) {
        color = 0xFFB74D;
        snprintf(status, sizeof(status), "上次结果：未完成");
    } else if (mode->eta_s > 0) {
        snprintf(status, sizeof(status), "约 %d 秒", (int)mode->eta_s);
    } else {
        status[0] = '\0';
    }
    lv_label_set_text(zone->status_lbl, status);
    lv_obj_set_style_text_color(
        zone->status_lbl, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_state(zone->start_btn, LV_STATE_DISABLED, !mode->ok);
}

static void build_running_view(lv_obj_t *parent)
{
    s_ui.view_running = create_state_pane(parent);

    /* Stage progress bar + icon + label */
    lv_obj_t *stage_card = page_create_card(s_ui.view_running, false);
    lv_obj_set_width(stage_card, lv_pct(100));
    lv_obj_set_height(stage_card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(stage_card, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(stage_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(stage_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        stage_card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *stage_left = lv_obj_create(stage_card);
    style_clear_box(stage_left);
    lv_obj_set_size(stage_left, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(stage_left, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        stage_left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(stage_left, 8, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.run_stage_icon_lbl = page_create_label(
        stage_left, LV_SYMBOL_BULLET, UI_FONT_LABEL, lv_color_hex(SHOWROOM_COLOR_INFO));
    s_ui.run_stage_lbl = page_create_label(
        stage_left, "准备", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    lv_obj_t *dots_row = lv_obj_create(stage_card);
    style_clear_box(dots_row);
    lv_obj_set_size(dots_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(dots_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots_row, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    for (int i = 0; i < SHOWROOM_MAX_STAGE_DOTS; i++) {
        lv_obj_t *dot = lv_obj_create(dots_row);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 14, 14);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(dot, lv_color_hex(SHOWROOM_COLOR_MUTED), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
        s_ui.run_dots[i] = dot;
    }

    /* Step + narrator card */
    lv_obj_t *step_card = page_create_card(s_ui.view_running, false);
    lv_obj_set_width(step_card, lv_pct(100));
    lv_obj_set_flex_grow(step_card, 1);
    lv_obj_set_style_pad_all(step_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(step_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(step_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *step_top = lv_obj_create(step_card);
    style_clear_box(step_top);
    lv_obj_set_width(step_top, lv_pct(100));
    lv_obj_set_height(step_top, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(step_top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        step_top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_ui.run_step_lbl = page_create_label(
        step_top, "", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_set_flex_grow(s_ui.run_step_lbl, 1);
    lv_label_set_long_mode(s_ui.run_step_lbl, LV_LABEL_LONG_CLIP);

    s_ui.run_step_meta_lbl = page_create_label(
        step_top, "", UI_FONT_ZH_BODY, lv_color_hex(SHOWROOM_COLOR_INFO));

    s_ui.run_say_lbl = page_create_label(
        step_card, "", UI_FONT_ZH_BODY, lv_color_hex(0xE0E0E0));
    lv_obj_set_width(s_ui.run_say_lbl, lv_pct(100));
    lv_label_set_long_mode(s_ui.run_say_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_grow(s_ui.run_say_lbl, 1);

    s_ui.run_hint_lbl = page_create_label(
        step_card, "", UI_FONT_ZH_BODY, lv_color_hex(0xFFB74D));
    lv_obj_set_width(s_ui.run_hint_lbl, lv_pct(100));
    lv_label_set_long_mode(s_ui.run_hint_lbl, LV_LABEL_LONG_WRAP);

    /* Footer: timer + counts + long-press Abort button */
    lv_obj_t *foot = lv_obj_create(s_ui.view_running);
    style_clear_box(foot);
    lv_obj_set_width(foot, lv_pct(100));
    lv_obj_set_height(foot, 68);
    lv_obj_set_flex_flow(foot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(foot, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *timer_box = page_create_card(foot, false);
    lv_obj_set_height(timer_box, lv_pct(100));
    lv_obj_set_flex_grow(timer_box, 1);
    lv_obj_set_style_pad_ver(timer_box, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(timer_box, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(timer_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        timer_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(timer_box, 2, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.run_timer_lbl = page_create_label(
        timer_box, "0s / 0s", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.run_counts_lbl = page_create_label(
        timer_box, "通过 0 · 失败 0", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

    lv_obj_t *abort_btn = lv_button_create(foot);
    lv_obj_remove_flag(abort_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(abort_btn, 168, lv_pct(100));
    lv_obj_set_style_bg_color(abort_btn, lv_color_hex(SHOWROOM_COLOR_ABORT_BG), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(abort_btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(abort_btn, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(abort_btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(abort_btn, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(abort_btn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        abort_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(abort_btn, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.run_abort_lbl = page_create_label(
        abort_btn, "长按中止", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    s_ui.run_abort_bar = lv_bar_create(abort_btn);
    lv_obj_set_size(s_ui.run_abort_bar, lv_pct(100), 6);
    lv_bar_set_range(s_ui.run_abort_bar, 0, 100);
    lv_bar_set_value(s_ui.run_abort_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_ui.run_abort_bar, lv_color_hex(0x6A1B1A), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.run_abort_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.run_abort_bar, lv_color_hex(0xFFFFFF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_ui.run_abort_bar, LV_OPA_COVER, LV_PART_INDICATOR);

    lv_obj_add_event_cb(abort_btn, on_abort_btn_event, LV_EVENT_ALL, NULL);
    s_ui.run_abort_btn = abort_btn;
}

static void build_aborting_view(lv_obj_t *parent)
{
    s_ui.view_aborting = create_state_pane(parent);

    lv_obj_t *card = page_create_card(s_ui.view_aborting, false);
    lv_obj_set_size(card, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 16, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *sp = lv_spinner_create(card);
    lv_spinner_set_anim_params(sp, 1000, 220);
    lv_obj_set_size(sp, 76, 76);
    lv_obj_set_style_arc_color(sp, lv_color_hex(SHOWROOM_COLOR_WARN), LV_PART_INDICATOR);

    (void)page_create_label(
        card, "正在复位…", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    (void)page_create_label(
        card, "正在收尾并释放舵机，请稍候", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
}

static void build_result_view(lv_obj_t *parent)
{
    s_ui.view_result = create_state_pane(parent);

    s_ui.res_banner = page_create_card(s_ui.view_result, false);
    lv_obj_set_width(s_ui.res_banner, lv_pct(100));
    lv_obj_set_height(s_ui.res_banner, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(s_ui.res_banner, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.res_banner, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(s_ui.res_banner, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        s_ui.res_banner, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_ui.res_banner, 4, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.res_badge_lbl = page_create_label(
        s_ui.res_banner, "PASS", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.res_counts_lbl = page_create_label(
        s_ui.res_banner, "", UI_FONT_ZH_BODY, lv_color_hex(0xEEEEEE));

    s_ui.res_failed_list = page_create_card(s_ui.view_result, false);
    lv_obj_set_width(s_ui.res_failed_list, lv_pct(100));
    lv_obj_set_flex_grow(s_ui.res_failed_list, 1);
    lv_obj_add_flag(s_ui.res_failed_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_ui.res_failed_list, LV_DIR_VER);
    lv_obj_set_flex_flow(s_ui.res_failed_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(s_ui.res_failed_list, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(s_ui.res_failed_list, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *btn_row = lv_obj_create(s_ui.view_result);
    style_clear_box(btn_row);
    lv_obj_set_width(btn_row, lv_pct(100));
    lv_obj_set_height(btn_row, 58);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(btn_row, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.res_retry_btn = create_action_btn(
        btn_row, "再测一次", SHOWROOM_COLOR_OK, UI_FONT_ZH_TITLE, 58, NULL);
    lv_obj_set_flex_grow(s_ui.res_retry_btn, 1);
    lv_obj_add_event_cb(s_ui.res_retry_btn, on_retry_clicked, LV_EVENT_CLICKED, NULL);

    s_ui.res_reset_btn = create_action_btn(
        btn_row, "返回", 0x455A64, UI_FONT_ZH_TITLE, 58, NULL);
    lv_obj_set_flex_grow(s_ui.res_reset_btn, 1);
    lv_obj_add_event_cb(s_ui.res_reset_btn, on_reset_clicked, LV_EVENT_CLICKED, NULL);
}

static void build_locked_view(lv_obj_t *parent)
{
    s_ui.view_locked = create_state_pane(parent);

    lv_obj_t *card = page_create_card(s_ui.view_locked, false);
    lv_obj_set_size(card, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(card, lv_color_hex(0x3B1515), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(card, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(card, lv_color_hex(SHOWROOM_COLOR_FAIL), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(card, 20, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);

    (void)page_create_label(
        card, "LOCKED · 已锁定", UI_FONT_ZH_TITLE, lv_color_hex(0xFF8A80));
    (void)page_create_label(
        card, "请联系技术人员", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    s_ui.locked_err_lbl = page_create_label(
        card, "", UI_FONT_ZH_BODY, lv_color_hex(0xFFCDD2));
    lv_obj_set_width(s_ui.locked_err_lbl, lv_pct(100));
    lv_obj_set_style_text_align(s_ui.locked_err_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_label_set_long_mode(s_ui.locked_err_lbl, LV_LABEL_LONG_WRAP);

    s_ui.locked_meta_lbl = page_create_label(
        card, "左滑进入维护页可解除锁定", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_obj_set_style_text_align(s_ui.locked_meta_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
}

/* ── Snapshot application (caller holds LVGL lock) ───────────────────────── */

static uint32_t compute_failed_hash(const struct showroom_snapshot *snap)
{
    uint32_t h = 2166136261U ^ (uint32_t)snap->failed_count;
    for (uint8_t i = 0; i < snap->failed_count; i++) {
        for (const char *p = snap->failed[i].label; *p; p++) {
            h = (h ^ (uint8_t)*p) * 16777619U;
        }
        for (const char *p = snap->failed[i].reason; *p; p++) {
            h = (h ^ (uint8_t)*p) * 16777619U;
        }
    }
    return h;
}

static void apply_snapshot_locked(const struct showroom_snapshot *snap)
{
    if (s_ui.root == NULL || snap == NULL) {
        return;
    }

    s_last_state = snap->state;
    if (snap->state != SHOWROOM_STATE_RUNNING) {
        abort_timer_stop();
    }

    /* Notice bar (cmd timeout / BUSY / ack error) */
    if (snap->notice_msg[0] != '\0') {
        lv_label_set_text(s_ui.notice_lbl, snap->notice_msg);
        lv_obj_remove_flag(s_ui.notice_bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ui.notice_bar, LV_OBJ_FLAG_HIDDEN);
    }

    /* Offline overlay */
    set_pane_visible(s_ui.offline_overlay, snap->offline_overlay);

    /* Determine active view */
    enum showroom_state_kind active =
        snap->has_state ? snap->state : SHOWROOM_STATE_IDLE;
    set_pane_visible(s_ui.view_idle, active == SHOWROOM_STATE_IDLE);
    set_pane_visible(s_ui.view_preflight, active == SHOWROOM_STATE_PREFLIGHT);
    set_pane_visible(s_ui.view_ready, active == SHOWROOM_STATE_READY);
    set_pane_visible(s_ui.view_running, active == SHOWROOM_STATE_RUNNING);
    set_pane_visible(s_ui.view_aborting, active == SHOWROOM_STATE_ABORTING);
    set_pane_visible(s_ui.view_result, active == SHOWROOM_STATE_RESULT);
    set_pane_visible(s_ui.view_locked, active == SHOWROOM_STATE_LOCKED);

    /* Retry needs RESULT and the result mode itself to be listed and available */
    bool can_retry = false;
    if (snap->state == SHOWROOM_STATE_RESULT) {
        const char *last_mode = snap->result_mode[0] ? snap->result_mode : snap->run_mode;
        for (uint8_t i = 0; i < snap->mode_count && last_mode[0] != '\0'; i++) {
            if (strcmp(snap->modes[i].key, last_mode) == 0) {
                can_retry = snap->modes[i].ok;
                break;
            }
        }
    }
    s_retry_allowed = can_retry;
    lv_obj_set_state(s_ui.res_retry_btn, LV_STATE_DISABLED, !can_retry);

    /* Rows also remember results, so refresh them in every state */
    for (size_t i = 0; i < SHOWROOM_MAX_MODES; i++) {
        set_pane_visible(s_ui.zones[i].card, i < snap->mode_count);
        if (i < snap->mode_count) {
            apply_zone_row(&s_ui.zones[i], &snap->modes[i], snap);
        }
    }

    /* Update IDLE widgets */
    if (active == SHOWROOM_STATE_IDLE) {
        char meta[96];
        if (snap->has_battery_v) {
            snprintf(meta, sizeof(meta), "待机 · %s · 电量 %.2fV",
                     snap->duck_sn[0] ? snap->duck_sn : "Demo Duck",
                     (double)snap->battery_v);
        } else {
            snprintf(meta, sizeof(meta), "待机 · %s · 电量 --",
                     snap->duck_sn[0] ? snap->duck_sn : "Demo Duck");
        }
        lv_label_set_text(s_ui.idle_meta_lbl, meta);

        const struct showroom_preflight_item *items[5] = {
            &snap->pf_duck, &snap->pf_script, &snap->pf_cam_a, &snap->pf_cam_b, &snap->pf_light
        };
        bool has_items = false;
        for (int i = 0; i < 5; i++) {
            if (items[i]->present) {
                has_items = true;
                break;
            }
        }
        for (int i = 0; i < 5; i++) {
            /* Missing keys are not applicable once the runner reports items.
             * Before any report, keep the current keys as grey placeholders;
             * legacy "script" only appears if a runner still reports it. */
            bool show = has_items ? items[i]->present : (i != 1);
            set_pane_visible(s_ui.idle_cells[i], show);
            uint32_t col = SHOWROOM_COLOR_MUTED;
            if (items[i]->present) {
                col = items[i]->ok ? SHOWROOM_COLOR_OK : SHOWROOM_COLOR_FAIL;
            }
            lv_obj_set_style_bg_color(
                s_ui.idle_dots[i], lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_label_set_text(s_ui.idle_msgs[i], items[i]->msg);
        }

        if (snap->has_error && snap->error_msg[0] != '\0') {
            lv_label_set_text(s_ui.idle_err_lbl, snap->error_msg);
            lv_obj_remove_flag(s_ui.idle_err_card, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ui.idle_err_card, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Update PREFLIGHT widgets */
    if (active == SHOWROOM_STATE_PREFLIGHT) {
        lv_label_set_text(
            s_ui.pf_duck_lbl, snap->duck_sn[0] ? snap->duck_sn : "");
    }

    /* Update READY widgets */
    if (active == SHOWROOM_STATE_READY) {
        char meta[96];
        if (snap->has_battery_v) {
            snprintf(meta, sizeof(meta), "就绪 · 请选择检测区域 · 电量 %.2fV", (double)snap->battery_v);
        } else {
            snprintf(meta, sizeof(meta), "就绪 · 请选择检测区域");
        }
        lv_label_set_text(s_ui.ready_meta_lbl, meta);
    }

    /* Update RUNNING widgets */
    if (active == SHOWROOM_STATE_RUNNING) {
        lv_label_set_text(s_ui.run_stage_icon_lbl, stage_icon_for_key(snap->stage_key));
        lv_label_set_text(
            s_ui.run_stage_lbl,
            snap->stage_label[0] ? snap->stage_label : snap->stage_key);

        int total = snap->stage_total;
        if (total < 0) total = 0;
        if (total > SHOWROOM_MAX_STAGE_DOTS) total = SHOWROOM_MAX_STAGE_DOTS;
        for (int i = 0; i < SHOWROOM_MAX_STAGE_DOTS; i++) {
            if (i < total) {
                lv_obj_remove_flag(s_ui.run_dots[i], LV_OBJ_FLAG_HIDDEN);
                uint32_t col = SHOWROOM_COLOR_MUTED;
                if (i + 1 < snap->stage_idx) {
                    col = SHOWROOM_COLOR_OK;
                } else if (i + 1 == snap->stage_idx) {
                    col = SHOWROOM_COLOR_INFO;
                }
                lv_obj_set_style_bg_color(
                    s_ui.run_dots[i], lv_color_hex(col), LV_PART_MAIN | LV_STATE_DEFAULT);
            } else {
                lv_obj_add_flag(s_ui.run_dots[i], LV_OBJ_FLAG_HIDDEN);
            }
        }

        lv_label_set_text(
            s_ui.run_step_lbl,
            snap->step_label[0] ? snap->step_label : snap->step_key);

        char smeta[48];
        if (snap->step_cam[0] != '\0') {
            snprintf(smeta, sizeof(smeta), "%d/%d · Cam %s",
                     (int)snap->step_idx, (int)snap->step_total, snap->step_cam);
        } else {
            snprintf(smeta, sizeof(smeta), "%d/%d",
                     (int)snap->step_idx, (int)snap->step_total);
        }
        lv_label_set_text(s_ui.run_step_meta_lbl, smeta);
        lv_label_set_text(s_ui.run_say_lbl, snap->step_say);

        /* A visitor holding the gamepad reads this from a distance */
        const zone_text_t *zone = zone_text_for_mode(snap->run_mode);
        bool visitor_acts = zone != NULL && zone->run_hint != NULL;
        lv_obj_set_style_text_font(
            s_ui.run_say_lbl, visitor_acts ? UI_FONT_ZH_TITLE : UI_FONT_ZH_BODY,
            LV_PART_MAIN | LV_STATE_DEFAULT);
        set_pane_visible(s_ui.run_hint_lbl, visitor_acts);
        if (visitor_acts) {
            lv_label_set_text(s_ui.run_hint_lbl, zone->run_hint);
        }

        char tbuf[48];
        snprintf(tbuf, sizeof(tbuf), "用时 %ds / 约 %ds",
                 (int)(snap->elapsed_s + 0.5f), (int)snap->eta_s);
        lv_label_set_text(s_ui.run_timer_lbl, tbuf);

        char cbuf[64];
        snprintf(cbuf, sizeof(cbuf), "通过 %d · 失败 %d",
                 (int)snap->count_pass, (int)snap->count_fail);
        lv_label_set_text(s_ui.run_counts_lbl, cbuf);
    }

    /* Update RESULT widgets */
    if (active == SHOWROOM_STATE_RESULT) {
        const char *rmode = snap->result_mode[0] ? snap->result_mode : snap->run_mode;
        snprintf(s_last_result_mode, sizeof(s_last_result_mode), "%s", rmode);

        uint32_t bg = SHOWROOM_COLOR_OK;
        const char *title = "PASS · 通过";
        switch (snap->result_kind) {
            case SHOWROOM_RESULT_FAIL:
                bg = SHOWROOM_COLOR_FAIL;
                title = "FAIL · 未通过";
                break;
            case SHOWROOM_RESULT_INCOMPLETE:
                bg = SHOWROOM_COLOR_WARN;
                title = "未完成 · 请再试一次";
                break;
            case SHOWROOM_RESULT_ABORTED:
                bg = 0x546E7A;
                title = "ABORTED · 已中止";
                break;
            case SHOWROOM_RESULT_PASS:
            default:
                bg = SHOWROOM_COLOR_OK;
                title = "PASS · 通过";
                break;
        }
        lv_obj_set_style_bg_color(s_ui.res_banner, lv_color_hex(bg), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_label_set_text(s_ui.res_badge_lbl, title);

        float dur = snap->result_duration_s > 0.0f ? snap->result_duration_s : snap->elapsed_s;
        char cbuf[96];
        snprintf(cbuf, sizeof(cbuf), "通过 %d · 失败 %d · 未判定 %d · 耗时 %ds",
                 (int)snap->count_pass, (int)snap->count_fail,
                 (int)(snap->count_na + snap->count_error), (int)(dur + 0.5f));
        lv_label_set_text(s_ui.res_counts_lbl, cbuf);

        uint32_t fhash = compute_failed_hash(snap);
        if (fhash != s_last_failed_hash) {
            s_last_failed_hash = fhash;
            lv_obj_clean(s_ui.res_failed_list);
            if (snap->failed_count == 0) {
                lv_obj_t *ok_lbl = page_create_label(
                    s_ui.res_failed_list, "全部通过，无故障项",
                    UI_FONT_ZH_BODY, lv_color_hex(0xA5D6A7));
                lv_obj_set_width(ok_lbl, lv_pct(100));
            } else {
                for (uint8_t i = 0; i < snap->failed_count; i++) {
                    char line[128];
                    const char *lbl = snap->failed[i].label[0]
                        ? snap->failed[i].label : snap->failed[i].key;
                    if (snap->failed[i].reason[0] != '\0') {
                        snprintf(line, sizeof(line), "× %s  [%s]", lbl,
                                 reason_text(snap->failed[i].reason));
                    } else if (strcmp(snap->failed[i].result, "NA") == 0) {
                        snprintf(line, sizeof(line), "× %s  [未判定]", lbl);
                    } else if (strcmp(snap->failed[i].result, "ERROR") == 0) {
                        snprintf(line, sizeof(line), "× %s  [设备异常]", lbl);
                    } else {
                        snprintf(line, sizeof(line), "× %s  [%s]", lbl, snap->failed[i].result);
                    }
                    lv_obj_t *row = page_create_label(
                        s_ui.res_failed_list, line, UI_FONT_ZH_BODY, lv_color_hex(0xFFCDD2));
                    lv_obj_set_width(row, lv_pct(100));
                    lv_label_set_long_mode(row, LV_LABEL_LONG_WRAP);
                }
            }
        }
    }

    /* Update LOCKED widgets */
    if (active == SHOWROOM_STATE_LOCKED) {
        lv_label_set_text(
            s_ui.locked_err_lbl,
            snap->error_msg[0] ? snap->error_msg : "连续系统性失败，已停止演示");
        char lmeta[96];
        snprintf(lmeta, sizeof(lmeta), "连续失败 %d 次 · 左滑进入维护页解除锁定",
                 (int)snap->fail_streak);
        lv_label_set_text(s_ui.locked_meta_lbl, lmeta);
    }
}

static void on_showroom_state_event(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    (void)event_data;
    if (id != VIEW_EVENT_SHOWROOM_STATE) {
        return;
    }

    struct showroom_snapshot *snap = showroom_snapshot_alloc();
    if (snap == NULL) {
        return;
    }
    if (!showroom_store_get_snapshot(snap)) {
        showroom_snapshot_free(snap);
        return;
    }

    lv_port_sem_take();
    apply_snapshot_locked(snap);
    lv_port_sem_give();
    showroom_snapshot_free(snap);
}

void page_showroom_create(lv_obj_t *tile)
{
    if (tile == NULL) {
        ESP_LOGE(TAG, "showroom tile is NULL");
        return;
    }

    memset(&s_ui, 0, sizeof(s_ui));
    s_last_failed_hash = 0xFFFFFFFFU;

    lv_obj_t *content = page_create_shell(tile, "展厅质检");
    if (content == NULL) {
        return;
    }

    /* Use Chinese font for the header title label (first child of header) */
    lv_obj_t *shell = lv_obj_get_parent(content);
    lv_obj_t *header = lv_obj_get_child(shell, 0);
    if (header != NULL) {
        lv_obj_t *title_lbl = lv_obj_get_child(header, 0);
        if (title_lbl != NULL) {
            lv_obj_set_style_text_font(
                title_lbl, UI_FONT_ZH_TITLE, LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }

    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(content, 18, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(content, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.root = content;
    lv_obj_add_event_cb(content, on_root_delete, LV_EVENT_DELETE, NULL);

    /* Notice banner */
    s_ui.notice_bar = page_create_card(content, false);
    lv_obj_set_width(s_ui.notice_bar, lv_pct(100));
    lv_obj_set_height(s_ui.notice_bar, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_ui.notice_bar, lv_color_hex(0x6D4C00), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(s_ui.notice_bar, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.notice_bar, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.notice_lbl = page_create_label(
        s_ui.notice_bar, "", UI_FONT_ZH_BODY, lv_color_hex(0xFFF8E1));
    lv_obj_set_width(s_ui.notice_lbl, lv_pct(100));
    lv_obj_set_style_text_align(s_ui.notice_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(s_ui.notice_bar, LV_OBJ_FLAG_HIDDEN);

    build_idle_view(content);
    build_preflight_view(content);
    build_ready_view(content);
    build_running_view(content);
    build_aborting_view(content);
    build_result_view(content);
    build_locked_view(content);

    /* Full-tile offline overlay (sibling of shell so Settings/Wi-Fi stay on top) */
    s_ui.offline_overlay = lv_obj_create(tile);
    lv_obj_remove_flag(s_ui.offline_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_ui.offline_overlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_ui.offline_overlay, lv_color_hex(0x0A0D10), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(s_ui.offline_overlay, 220, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(s_ui.offline_overlay, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(s_ui.offline_overlay, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(s_ui.offline_overlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        s_ui.offline_overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *off_card = page_create_card(s_ui.offline_overlay, false);
    lv_obj_set_width(off_card, 340);
    lv_obj_set_height(off_card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(off_card, 24, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(off_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        off_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(off_card, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    (void)page_create_label(
        off_card, "控制器离线", UI_FONT_ZH_TITLE, lv_color_hex(0xFF8A80));
    (void)page_create_label(
        off_card, "请检查网络或控制器服务", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

    /* Apply initial snapshot */
    struct showroom_snapshot *snap = showroom_snapshot_alloc();
    if (snap == NULL) {
        return;
    }
    if (showroom_store_get_snapshot(snap)) {
        apply_snapshot_locked(snap);
    }
    showroom_snapshot_free(snap);
}

void page_showroom_subscribe(void)
{
    if (s_subscribed) {
        return;
    }
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_SHOWROOM_STATE, on_showroom_state_event, NULL) ? ESP_OK : ESP_FAIL);
    s_subscribed = true;
}
