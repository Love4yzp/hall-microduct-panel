#include "page_showroom_maint.h"

#include "esp_err.h"
#include "esp_log.h"
#include "i18n.h"
#include "lv_port.h"
#include "page_showroom_text.h"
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

static const char *TAG = "page_showroom_maint";

typedef struct {
    lv_obj_t *root;
    lv_obj_t *title_lbl;
    lv_obj_t *status_dot;
    lv_obj_t *status_lbl;
    lv_obj_t *notice_lbl;
    lv_obj_t *preflight_btn;
    lv_obj_t *preflight_lbl;
    lv_obj_t *lamp_off_btn;
    lv_obj_t *lamp_off_lbl;
    lv_obj_t *unlock_btn;
    lv_obj_t *unlock_lbl;
    lv_obj_t *dev_rows[SHOWROOM_DEVICE_MAX];
    lv_obj_t *dev_names[SHOWROOM_DEVICE_MAX];
    lv_obj_t *dev_msgs[SHOWROOM_DEVICE_MAX];
    lv_obj_t *url_title_lbl;
    lv_obj_t *url_lbl;
    lv_obj_t *url_hint_lbl;
    lv_obj_t *qr_obj;
} maint_ui_t;

static maint_ui_t s_ui;
static bool s_subscribed = false;
static char s_last_qr_url[128] = "";

static void post_maint_cmd(enum showroom_cmd_kind kind)
{
    struct view_data_showroom_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)kind;
    view_event_delivery_t delivery =
        view_event_post_command(VIEW_EVENT_SHOWROOM_CMD, &cmd, sizeof(cmd));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED) {
        ESP_LOGW(TAG, "maint cmd %u rejected (delivery=%d)", (unsigned)kind, (int)delivery);
    }
}

static void on_preflight_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_PREFLIGHT);
}

static void on_duck_reset_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_DUCK_RESET);
}

static void on_unlock_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_UNLOCK);
}

static void on_root_delete(lv_event_t *e)
{
    (void)e;
    memset(&s_ui, 0, sizeof(s_ui));
    s_last_qr_url[0] = '\0';
}

static lv_obj_t *create_maint_btn(
    lv_obj_t *parent, const char *text, uint32_t bg_hex, lv_event_cb_t cb,
    lv_obj_t **out_lbl)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_grow(btn, 1);
    lv_obj_set_height(btn, lv_pct(100));
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x3A3F45), LV_PART_MAIN | LV_STATE_DISABLED);
    lv_obj_set_style_radius(btn, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *lbl = page_create_label(
        btn, text, UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_center(lbl);
    if (out_lbl != NULL) {
        *out_lbl = lbl;
    }
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    return btn;
}

static void refresh_static_texts_locked(void)
{
    if (s_ui.root == NULL) {
        return;
    }
    if (s_ui.title_lbl != NULL) {
        lv_label_set_text(s_ui.title_lbl, i18n_str(I18N_MAINT_TITLE));
    }
    if (s_ui.preflight_lbl != NULL) {
        lv_label_set_text(s_ui.preflight_lbl, i18n_str(I18N_MAINT_BTN_RECHECK));
    }
    if (s_ui.lamp_off_lbl != NULL) {
        lv_label_set_text(s_ui.lamp_off_lbl, i18n_str(I18N_MAINT_BTN_LAMP_OFF));
    }
    if (s_ui.unlock_lbl != NULL) {
        lv_label_set_text(s_ui.unlock_lbl, i18n_str(I18N_MAINT_BTN_UNLOCK));
    }
    if (s_ui.url_title_lbl != NULL) {
        lv_label_set_text(s_ui.url_title_lbl, i18n_str(I18N_MAINT_URL_TITLE));
    }
    if (s_ui.url_hint_lbl != NULL) {
        lv_label_set_text(s_ui.url_hint_lbl, i18n_str(I18N_MAINT_URL_HINT));
    }
}

static void apply_maint_snapshot_locked(const struct showroom_snapshot *snap)
{
    if (s_ui.root == NULL || snap == NULL) {
        return;
    }

    bool linked = !snap->offline_overlay;
    lv_obj_set_style_bg_color(
        s_ui.status_dot, lv_color_hex(linked ? 0x81C784 : 0xFF8A80),
        LV_PART_MAIN | LV_STATE_DEFAULT);
    if (linked) {
        lv_label_set_text_fmt(
            s_ui.status_lbl, i18n_str(I18N_MAINT_RUNNER_ONLINE_FMT),
            showroom_state_text(snap->has_state ? snap->state : SHOWROOM_STATE_UNKNOWN));
    } else {
        lv_label_set_text(
            s_ui.status_lbl,
            !snap->mqtt_connected ? i18n_str(I18N_MAINT_MQTT_OFFLINE)
                : snap->runner_online ? i18n_str(I18N_MAINT_RUNNER_NO_REPLY)
                : i18n_str(I18N_MAINT_RUNNER_OFFLINE));
    }
    char notice[128];
    showroom_format_notice(snap, notice, sizeof(notice));
    lv_label_set_text(s_ui.notice_lbl, notice);

    /* Offer only what the runner accepts in this state (PROTOCOL.md section 4). */
    enum showroom_state_kind st = snap->state;
    bool resting = linked && snap->has_state &&
                   (st == SHOWROOM_STATE_IDLE || st == SHOWROOM_STATE_READY ||
                    st == SHOWROOM_STATE_RESULT);
    bool locked = linked && snap->has_state && st == SHOWROOM_STATE_LOCKED;
    lv_obj_set_state(s_ui.preflight_btn, LV_STATE_DISABLED, !resting);
    lv_obj_set_state(s_ui.lamp_off_btn, LV_STATE_DISABLED, !resting && !locked);
    lv_obj_set_state(s_ui.unlock_btn, LV_STATE_DISABLED, !locked);

    /* Raw device messages belong here, for the technician. */
    struct showroom_device_view devices[SHOWROOM_DEVICE_MAX];
    size_t count = showroom_list_devices(snap, devices);
    for (size_t i = 0; i < SHOWROOM_DEVICE_MAX; i++) {
        if (i >= count) {
            lv_obj_add_flag(s_ui.dev_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const struct showroom_preflight_item *item = devices[i].item;
        lv_obj_remove_flag(s_ui.dev_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_ui.dev_names[i], devices[i].name);
        char msg[96];
        int n = snprintf(msg, sizeof(msg), "%s%s%s",
                         item->ok ? i18n_str(I18N_SR_DEV_OK) : i18n_str(I18N_SR_DEV_ERR),
                         item->msg[0] ? " · " : "", item->msg);
        /* battery_v is read from the light-zone duck, not from state.duck */
        if (item == &snap->pf_duck && item->ok && snap->has_battery_v &&
            n >= 0 && (size_t)n < sizeof(msg)) {
            snprintf(msg + n, sizeof(msg) - (size_t)n, " · %.2fV", (double)snap->battery_v);
        }
        lv_label_set_text(s_ui.dev_msgs[i], msg);
        lv_obj_set_style_text_color(
            s_ui.dev_msgs[i], lv_color_hex(item->ok ? 0x81C784 : 0xFF8A80),
            LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    const char *url = snap->dashboard_url[0] ? snap->dashboard_url : i18n_str(I18N_MAINT_URL_EMPTY);
    lv_label_set_text(s_ui.url_lbl, url);

#if LV_USE_QRCODE
    if (s_ui.qr_obj != NULL && snap->dashboard_url[0] != '\0' &&
        strcmp(s_last_qr_url, snap->dashboard_url) != 0) {
        snprintf(s_last_qr_url, sizeof(s_last_qr_url), "%s", snap->dashboard_url);
        lv_qrcode_update(s_ui.qr_obj, snap->dashboard_url, strlen(snap->dashboard_url));
        lv_obj_remove_flag(s_ui.qr_obj, LV_OBJ_FLAG_HIDDEN);
    } else if (s_ui.qr_obj != NULL && snap->dashboard_url[0] == '\0') {
        lv_obj_add_flag(s_ui.qr_obj, LV_OBJ_FLAG_HIDDEN);
    }
#endif
}

static void refresh_from_store_locked(void)
{
    struct showroom_snapshot *snap = showroom_snapshot_alloc();
    if (snap == NULL) {
        return;
    }
    if (showroom_store_get_snapshot(snap)) {
        apply_maint_snapshot_locked(snap);
    }
    showroom_snapshot_free(snap);
}

static void on_showroom_state_event(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    (void)event_data;
    if (id != VIEW_EVENT_SHOWROOM_STATE) {
        return;
    }
    lv_port_sem_take();
    refresh_from_store_locked();
    lv_port_sem_give();
}

static void on_lang_changed_event(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    (void)event_data;
    if (id != VIEW_EVENT_LANG_CHANGED) {
        return;
    }
    lv_port_sem_take();
    refresh_static_texts_locked();
    refresh_from_store_locked();
    lv_port_sem_give();
}

void page_showroom_maint_create(lv_obj_t *tile)
{
    if (tile == NULL) {
        ESP_LOGE(TAG, "maint tile is NULL");
        return;
    }

    memset(&s_ui, 0, sizeof(s_ui));
    s_last_qr_url[0] = '\0';

    lv_obj_t *content = page_create_shell(tile, i18n_str(I18N_MAINT_TITLE));
    if (content == NULL) {
        return;
    }

    lv_obj_t *shell = lv_obj_get_parent(content);
    lv_obj_t *header = lv_obj_get_child(shell, 0);
    if (header != NULL) {
        lv_obj_t *title_lbl = lv_obj_get_child(header, 0);
        if (title_lbl != NULL) {
            s_ui.title_lbl = title_lbl;
            lv_obj_set_style_text_font(
                title_lbl, UI_FONT_ZH_TITLE, LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }

    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(content, 18, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(content, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.root = content;
    lv_obj_add_event_cb(content, on_root_delete, LV_EVENT_DELETE, NULL);

    /* Runner status row */
    lv_obj_t *st_card = page_create_card(content, false);
    lv_obj_set_width(st_card, lv_pct(100));
    lv_obj_set_height(st_card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(st_card, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(st_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(st_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        st_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(st_card, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.status_dot = lv_obj_create(st_card);
    lv_obj_remove_flag(s_ui.status_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_ui.status_dot, 14, 14);
    lv_obj_set_style_radius(s_ui.status_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(s_ui.status_dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(s_ui.status_dot, lv_color_hex(0xE53935), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(s_ui.status_dot, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.status_lbl = page_create_label(
        st_card, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.notice_lbl = page_create_label(
        st_card, "", UI_FONT_ZH_BODY, lv_color_hex(0xFFB74D));
    lv_obj_set_flex_grow(s_ui.notice_lbl, 1);
    lv_label_set_long_mode(s_ui.notice_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(
        s_ui.notice_lbl, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *btn_row = lv_obj_create(content);
    lv_obj_remove_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn_row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(btn_row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(btn_row, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_size(btn_row, lv_pct(100), 56);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    s_ui.preflight_btn = create_maint_btn(
        btn_row, i18n_str(I18N_MAINT_BTN_RECHECK), 0x1976D2,
        on_preflight_clicked, &s_ui.preflight_lbl);
    s_ui.lamp_off_btn = create_maint_btn(
        btn_row, i18n_str(I18N_MAINT_BTN_LAMP_OFF), 0x455A64,
        on_duck_reset_clicked, &s_ui.lamp_off_lbl);
    s_ui.unlock_btn = create_maint_btn(
        btn_row, i18n_str(I18N_MAINT_BTN_UNLOCK), 0xB45309,
        on_unlock_clicked, &s_ui.unlock_lbl);

    lv_obj_t *dev_card = page_create_card(content, false);
    lv_obj_set_width(dev_card, lv_pct(100));
    lv_obj_set_height(dev_card, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(dev_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(dev_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(dev_card, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(dev_card, LV_FLEX_FLOW_COLUMN);
    for (size_t i = 0; i < SHOWROOM_DEVICE_MAX; i++) {
        lv_obj_t *row = lv_obj_create(dev_card);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_column(row, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        s_ui.dev_rows[i] = row;
        s_ui.dev_names[i] = page_create_label(
            row, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
        s_ui.dev_msgs[i] = page_create_label(
            row, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
        lv_obj_set_flex_grow(s_ui.dev_msgs[i], 1);
        lv_label_set_long_mode(s_ui.dev_msgs[i], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(
            s_ui.dev_msgs[i], LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    /* Dashboard URL + QR code card */
    lv_obj_t *qr_card = page_create_card(content, false);
    lv_obj_set_width(qr_card, lv_pct(100));
    lv_obj_set_flex_grow(qr_card, 1);
    lv_obj_set_style_pad_all(qr_card, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(qr_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        qr_card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(qr_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);

#if LV_USE_QRCODE
    s_ui.qr_obj = lv_qrcode_create(qr_card);
    lv_qrcode_set_size(s_ui.qr_obj, 104);
    lv_qrcode_set_dark_color(s_ui.qr_obj, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(s_ui.qr_obj, lv_color_hex(0xFFFFFF));
    lv_obj_set_style_border_color(s_ui.qr_obj, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_ui.qr_obj, 4, 0);
    lv_obj_add_flag(s_ui.qr_obj, LV_OBJ_FLAG_HIDDEN);
#endif

    lv_obj_t *url_col = lv_obj_create(qr_card);
    lv_obj_remove_flag(url_col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(url_col, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(url_col, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(url_col, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_grow(url_col, 1);
    lv_obj_set_height(url_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(url_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(url_col, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.url_title_lbl = page_create_label(
        url_col, i18n_str(I18N_MAINT_URL_TITLE), UI_FONT_ZH_BODY,
        lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.url_lbl = page_create_label(
        url_col, i18n_str(I18N_MAINT_URL_EMPTY), UI_FONT_ZH_BODY,
        lv_color_hex(0x81D4FA));
    lv_obj_set_width(s_ui.url_lbl, lv_pct(100));
    lv_label_set_long_mode(s_ui.url_lbl, LV_LABEL_LONG_WRAP);
    s_ui.url_hint_lbl = page_create_label(
        url_col, i18n_str(I18N_MAINT_URL_HINT), UI_FONT_ZH_BODY,
        lv_color_hex(UI_COLOR_TEXT_MUTED));

    refresh_from_store_locked();
}

void page_showroom_maint_subscribe(void)
{
    if (s_subscribed) {
        return;
    }
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_SHOWROOM_STATE, on_showroom_state_event, NULL) ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_LANG_CHANGED, on_lang_changed_event, NULL) ? ESP_OK : ESP_FAIL);
    s_subscribed = true;
}
