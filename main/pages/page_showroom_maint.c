#include "page_showroom_maint.h"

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

static const char *TAG = "page_showroom_maint";

static const int32_t k_maint_cols[] = {
    LV_GRID_FR(1),
    LV_GRID_FR(1),
    LV_GRID_TEMPLATE_LAST,
};

static const int32_t k_maint_rows[] = {
    58,
    58,
    LV_GRID_TEMPLATE_LAST,
};

typedef struct {
    lv_obj_t *root;
    lv_obj_t *status_dot;
    lv_obj_t *status_lbl;
    lv_obj_t *light_btn;
    lv_obj_t *light_lbl;
    lv_obj_t *unlock_btn;
    lv_obj_t *url_lbl;
    lv_obj_t *qr_obj;
} maint_ui_t;

static maint_ui_t s_ui;
static bool s_subscribed = false;
static enum showroom_light_state s_light_state = SHOWROOM_LIGHT_UNKNOWN;
static char s_last_qr_url[128] = "";

static void post_maint_cmd(enum showroom_cmd_kind kind, bool on)
{
    struct view_data_showroom_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)kind;
    cmd.on = on;
    view_event_delivery_t delivery =
        view_event_post_command(VIEW_EVENT_SHOWROOM_CMD, &cmd, sizeof(cmd));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED) {
        ESP_LOGW(TAG, "maint cmd %u rejected (delivery=%d)", (unsigned)kind, (int)delivery);
    }
}

static void on_preflight_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_PREFLIGHT, false);
}

static void on_duck_reset_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_DUCK_RESET, false);
}

static void on_light_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_LIGHT, s_light_state != SHOWROOM_LIGHT_ON);
}

static void on_unlock_clicked(lv_event_t *e)
{
    (void)e;
    post_maint_cmd(SHOWROOM_CMD_UNLOCK, false);
}

static void on_root_delete(lv_event_t *e)
{
    (void)e;
    memset(&s_ui, 0, sizeof(s_ui));
    s_last_qr_url[0] = '\0';
}

static lv_obj_t *create_maint_btn(
    lv_obj_t *parent,
    const char *text,
    uint32_t bg_hex,
    int32_t col,
    int32_t row,
    lv_event_cb_t cb,
    lv_obj_t **out_lbl)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(btn, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_grid_cell(
        btn, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);

    lv_obj_t *lbl = page_create_label(
        btn, text, UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_center(lbl);
    if (out_lbl != NULL) {
        *out_lbl = lbl;
    }
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    return btn;
}

static void apply_maint_snapshot_locked(const struct showroom_snapshot *snap)
{
    if (s_ui.root == NULL || snap == NULL) {
        return;
    }

    s_light_state = snap->light_state;

    uint32_t dot_col = snap->runner_online ? 0x43A047 : 0xE53935;
    lv_obj_set_style_bg_color(
        s_ui.status_dot, lv_color_hex(dot_col), LV_PART_MAIN | LV_STATE_DEFAULT);

    char sbuf[96];
    snprintf(sbuf, sizeof(sbuf), "控制器: %s · 状态: %s",
             snap->runner_online ? "在线" : "离线",
             showroom_state_name(snap->state));
    lv_label_set_text(s_ui.status_lbl, sbuf);

    if (snap->light_state == SHOWROOM_LIGHT_ON) {
        lv_label_set_text(s_ui.light_lbl, "灯箱: 已开");
        lv_obj_set_style_bg_color(
            s_ui.light_btn, lv_color_hex(0xF57C00), LV_PART_MAIN | LV_STATE_DEFAULT);
    } else if (snap->light_state == SHOWROOM_LIGHT_OFF) {
        lv_label_set_text(s_ui.light_lbl, "灯箱: 已关");
        lv_obj_set_style_bg_color(
            s_ui.light_btn, lv_color_hex(0x455A64), LV_PART_MAIN | LV_STATE_DEFAULT);
    } else {
        lv_label_set_text(s_ui.light_lbl, "灯箱: 未知");
        lv_obj_set_style_bg_color(
            s_ui.light_btn, lv_color_hex(0x546E7A), LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    if (snap->state == SHOWROOM_STATE_LOCKED) {
        lv_obj_set_style_bg_color(
            s_ui.unlock_btn, lv_color_hex(0xD84315), LV_PART_MAIN | LV_STATE_DEFAULT);
    } else {
        lv_obj_set_style_bg_color(
            s_ui.unlock_btn, lv_color_hex(0x455A64), LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    const char *url = snap->dashboard_url[0] ? snap->dashboard_url : "未配置大屏地址";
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
    apply_maint_snapshot_locked(snap);
    lv_port_sem_give();
    showroom_snapshot_free(snap);
}

void page_showroom_maint_create(lv_obj_t *tile)
{
    if (tile == NULL) {
        ESP_LOGE(TAG, "maint tile is NULL");
        return;
    }

    memset(&s_ui, 0, sizeof(s_ui));
    s_last_qr_url[0] = '\0';

    lv_obj_t *content = page_create_shell(tile, "系统维护");
    if (content == NULL) {
        return;
    }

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
    lv_obj_set_style_pad_row(content, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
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
        st_card, "控制器: 离线", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    /* 2x2 Maintenance action buttons */
    lv_obj_t *grid = lv_obj_create(content);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(grid, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_width(grid, lv_pct(100));
    lv_obj_set_height(grid, LV_SIZE_CONTENT);
    lv_obj_set_grid_dsc_array(grid, k_maint_cols, k_maint_rows);
    lv_obj_set_style_pad_row(grid, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(grid, 8, LV_PART_MAIN | LV_STATE_DEFAULT);

    (void)create_maint_btn(grid, "重新自检", 0x0288D1, 0, 0, on_preflight_clicked, NULL);
    (void)create_maint_btn(grid, "鸭子复位", 0x546E7A, 1, 0, on_duck_reset_clicked, NULL);
    s_ui.light_btn = create_maint_btn(grid, "灯箱: 未知", 0x546E7A, 0, 1, on_light_clicked, &s_ui.light_lbl);
    s_ui.unlock_btn = create_maint_btn(grid, "解除锁定", 0x455A64, 1, 1, on_unlock_clicked, NULL);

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
    lv_qrcode_set_size(s_ui.qr_obj, 118);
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

    (void)page_create_label(
        url_col, "大屏地址", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.url_lbl = page_create_label(
        url_col, "未配置大屏地址", UI_FONT_ZH_BODY, lv_color_hex(0x81D4FA));
    lv_obj_set_width(s_ui.url_lbl, lv_pct(100));
    lv_label_set_long_mode(s_ui.url_lbl, LV_LABEL_LONG_WRAP);
    (void)page_create_label(
        url_col, "扫码查看详情", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

    struct showroom_snapshot *snap = showroom_snapshot_alloc();
    if (snap == NULL) {
        return;
    }
    if (showroom_store_get_snapshot(snap)) {
        apply_maint_snapshot_locked(snap);
    }
    showroom_snapshot_free(snap);
}

void page_showroom_maint_subscribe(void)
{
    if (s_subscribed) {
        return;
    }
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_SHOWROOM_STATE, on_showroom_state_event, NULL) ? ESP_OK : ESP_FAIL);
    s_subscribed = true;
}
