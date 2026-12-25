#include "page_showroom.h"

#include "esp_err.h"
#include "esp_log.h"
#include "lv_port.h"
#include "page_showroom_text.h"
#include "page_style.h"
#include "showroom_photo.h"
#include "showroom_photo_jpeg.h"
#include "showroom_protocol.h"
#include "showroom_stations.h"
#include "showroom_store.h"
#include "view_data_types.h"
#include "view_event.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "page_showroom";

/* Green, red, orange and grey only ever mean a result; blue is for actions. */
#define SHOWROOM_COLOR_OK        0x2E7D32
#define SHOWROOM_COLOR_FAIL      0xC62828
#define SHOWROOM_COLOR_WARN      0xB45309
#define SHOWROOM_COLOR_FAULT     0x546E7A
#define SHOWROOM_COLOR_ACTION    0x1976D2
#define SHOWROOM_COLOR_SECONDARY 0x455A64
#define SHOWROOM_COLOR_INFO      0x4FC3F7
#define SHOWROOM_COLOR_ABORT_BG  0x8E1B1B
/* Text on dark cards */
#define SHOWROOM_TEXT_OK         0x81C784
#define SHOWROOM_TEXT_FAIL       0xFF8A80
#define SHOWROOM_TEXT_WARN       0xFFB74D
#define SHOWROOM_TEXT_FAULT      0xB0BEC5
#define SHOWROOM_ABORT_HOLD_MS   2000U

/* Judged photos: 400 x 225 source; thumbnails focus-crop to the box, zoom shows all. */
#define PHOTO_FALLBACK_W  222
#define PHOTO_FALLBACK_H  124
#define PHOTO_MIN_H       124
#define PHOTO_REASON_MAXH 144
#define PHOTO_ZOOM_W      436
#define PHOTO_ZOOM_H      245
#define PHOTO_COLOR_BG    0x0F1418
#define PHOTO_COLOR_FRAME 0x3A4048

/*
 * What each inspection zone means to a visitor. The name always comes from the
 * runner, so the panel and the big screen agree.
 */
typedef struct {
    const char *mode;
    const char *guide;
    const char *run_hint; /* shown while running when the visitor must act */
    const char *stand_key; /* empty until docs/showroom-pad-keys.json confirms it */
    const char *sit_key;
} zone_text_t;

static const zone_text_t k_zone_texts[] = {
    {"light", "自动检测 " SHOWROOM_LIGHT_DUCK " 的白灯，不用手柄", NULL, "", ""},
    {"motion", "用手柄让 " SHOWROOM_MOTION_DUCK " 站立、坐下\n不要长按 Select",
     "全身要在相机B画面内", SHOWROOM_KEY_STAND, SHOWROOM_KEY_SIT},
};

static void format_zone_guide(const zone_text_t *text, char *buf, size_t size)
{
    if (text->stand_key[0] == '\0' && text->sit_key[0] == '\0') {
        snprintf(buf, size, "%s", text->guide);
        return;
    }
    char how[96];
    if (text->stand_key[0] != '\0' && strcmp(text->stand_key, text->sit_key) == 0) {
        snprintf(how, sizeof(how), "按 %s 键站立，再按一次坐下", text->stand_key);
    } else if (text->stand_key[0] != '\0' && text->sit_key[0] != '\0') {
        snprintf(how, sizeof(how), "站立按 %s 键，坐下按 %s 键",
                 text->stand_key, text->sit_key);
    } else if (text->stand_key[0] != '\0') {
        snprintf(how, sizeof(how), "按 %s 键站立，再让它坐下", text->stand_key);
    } else {
        snprintf(how, sizeof(how), "站好，按 %s 键坐下", text->sit_key);
    }
    snprintf(buf, size, "%s：%s\n不要长按 Select", SHOWROOM_MOTION_DUCK, how);
}

/* One READY row per zone. */
typedef struct {
    lv_obj_t *card;
    lv_obj_t *title_lbl;
    lv_obj_t *guide_lbl;
    lv_obj_t *status_lbl;
    lv_obj_t *start_btn;
    lv_obj_t *start_lbl;
    char mode[24];
} zone_row_t;

typedef struct {
    lv_obj_t *box;          /* clickable rounded card filling its column */
    lv_obj_t *img;          /* shows the focus-cropped thumbnail */
    lv_obj_t *missing;      /* missing text when there is no photo */
    lv_obj_t *badge;        /* translucent pill overlaid on bottom-left corner */
    lv_obj_t *badge_lbl;    /* "亮灯"/"关灯" or "站立"/"坐下" */
    uint16_t *rgb565;       /* full 400x225 decoded frame (for zoom & recrop) */
    lv_image_dsc_t dsc;     /* describes rgb565 for enlarged view */
    uint16_t *thumb_rgb565; /* focus-cropped & scaled thumbnail buffer */
    lv_image_dsc_t thumb_dsc;
    int32_t w;
    int32_t h;
    bool has_focus;
    int32_t focus_x;
    int32_t thumb_box_w;
    int32_t thumb_box_h;
    char key[SHOWROOM_PHOTO_KEY_MAX];
    uint32_t generation;    /* model's generation of the loaded photo */
    bool loaded;
} photo_slot_t;

typedef struct {
    lv_obj_t *header;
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
    lv_obj_t *idle_title_lbl;
    lv_obj_t *idle_meta_lbl;
    lv_obj_t *idle_cells[SHOWROOM_DEVICE_MAX];
    lv_obj_t *idle_dots[SHOWROOM_DEVICE_MAX];
    lv_obj_t *idle_names[SHOWROOM_DEVICE_MAX];
    lv_obj_t *idle_msgs[SHOWROOM_DEVICE_MAX];
    lv_obj_t *idle_err_card;
    lv_obj_t *idle_err_lbl;

    /* READY widgets */
    zone_row_t zones[SHOWROOM_MAX_MODES];

    /* RUNNING widgets */
    lv_obj_t *run_mode_lbl;
    lv_obj_t *run_step_meta_lbl;
    lv_obj_t *run_progress;
    lv_obj_t *run_step_lbl;
    lv_obj_t *run_say_lbl;
    lv_obj_t *run_hint_lbl;
    lv_obj_t *run_fail_card;
    lv_obj_t *run_fail_lbl;
    lv_obj_t *run_timer_lbl;
    lv_obj_t *run_counts_lbl;
    lv_obj_t *run_abort_btn;
    lv_obj_t *run_abort_bar;
    lv_obj_t *run_abort_lbl;

    /* RESULT widgets */
    lv_obj_t *res_banner;
    lv_obj_t *res_icon_lbl;
    lv_obj_t *res_text_col;
    lv_obj_t *res_badge_lbl;
    lv_obj_t *res_meta_lbl;
    lv_obj_t *res_photo_row;
    photo_slot_t photo_slots[SHOWROOM_PHOTO_SLOT_COUNT];
    lv_obj_t *res_failed_list;
    lv_obj_t *res_btn_row;
    lv_obj_t *res_retry_btn;
    lv_obj_t *res_reset_btn;

    /* Enlarged judged photo: a modal over the tile; -1 = closed */
    lv_obj_t *zoom_modal;
    lv_obj_t *zoom_img;
    int8_t zoom_slot;

    /* LOCKED widgets */
    lv_obj_t *locked_err_lbl;

    /* Offline overlay */
    lv_obj_t *offline_overlay;
    lv_obj_t *offline_title_lbl;
    lv_obj_t *offline_msg_lbl;
} showroom_ui_t;

static showroom_ui_t s_ui;
static bool s_subscribed = false;
static char s_last_result_mode[24] = "";
static bool s_last_result_is_motion = false;
static char s_last_missing_text[SHOWROOM_PHOTO_SLOT_COUNT][32] = {
    "照片未收到", "照片未收到",
};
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

static const zone_text_t *zone_text_for_mode(const char *mode)
{
    for (size_t i = 0; i < sizeof(k_zone_texts) / sizeof(k_zone_texts[0]); i++) {
        if (strcmp(k_zone_texts[i].mode, mode) == 0) {
            return &k_zone_texts[i];
        }
    }
    return NULL;
}

static uint32_t step_result_text_color(const char *result)
{
    if (strcmp(result, "NA") == 0) {
        return SHOWROOM_TEXT_WARN;
    }
    return strcmp(result, "ERROR") == 0 ? SHOWROOM_TEXT_FAULT : SHOWROOM_TEXT_FAIL;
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

static void photo_slot_drop_frame(photo_slot_t *slot);

static void on_root_delete(lv_event_t *e)
{
    (void)e;
    abort_timer_stop();
    s_ui.zoom_slot = -1;
    s_ui.zoom_img = NULL;
    for (size_t i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        photo_slot_drop_frame(&s_ui.photo_slots[i]);
    }
    s_ui.zoom_modal = NULL; /* a child of lv_layer_top; deleted with the display */
    memset(&s_ui, 0, sizeof(s_ui));
}

/* ── Judged photos ───────────────────────────────────────────────────────── */

static const char *const k_photo_labels[2][SHOWROOM_PHOTO_SLOT_COUNT] = {
    {"亮灯", "关灯"},
    {"站立", "坐下"},
};
static const char *const k_photo_keys[2][SHOWROOM_PHOTO_SLOT_COUNT] = {
    {SHOWROOM_PHOTO_KEY_ON, SHOWROOM_PHOTO_KEY_OFF},
    {SHOWROOM_PHOTO_KEY_STAND, SHOWROOM_PHOTO_KEY_SIT},
};

/* 400 x 225 RGB565 is 180 KB; refuse anything far larger before allocating. */
#define PHOTO_FRAME_MAX_BYTES (1024U * 1024U)

static void close_zoom_locked(void);
static void refresh_zoom_locked(void);
static void set_pane_visible(lv_obj_t *pane, bool visible);
static void style_clear_box(lv_obj_t *obj);

/* Let go of a slot's decoded full frame and thumbnail. Caller holds LVGL lock. */
static void photo_slot_drop_frame(photo_slot_t *slot)
{
    if (s_ui.zoom_slot >= 0 &&
        &s_ui.photo_slots[(size_t)s_ui.zoom_slot] == slot &&
        s_ui.zoom_img != NULL) {
        lv_image_set_src(s_ui.zoom_img, NULL);
    }
    if (slot->img != NULL) {
        lv_image_set_src(slot->img, NULL);
    }
    if (slot->thumb_rgb565 != NULL) {
        lv_free(slot->thumb_rgb565);
        slot->thumb_rgb565 = NULL;
    }
    if (slot->rgb565 != NULL) {
        lv_free(slot->rgb565);
        slot->rgb565 = NULL;
    }
    slot->dsc.data = NULL;
    slot->thumb_dsc.data = NULL;
    slot->thumb_box_w = 0;
    slot->thumb_box_h = 0;
    slot->key[0] = '\0';
    slot->loaded = false;
}

/*
 * Decode the current photo of `key` into `slot`, with the lamp ring and the
 * head box drawn into the pixels (when present; motion photos have them null).
 * Runs under the LVGL lock: the model hands over a private JPEG copy, so
 * nothing else can touch the frame while LVGL draws it.
 */
static bool photo_slot_load(photo_slot_t *slot, const char *key)
{
    struct showroom_photo_copy copy;
    if (!showroom_photo_store_copy(key, &copy)) {
        return false;
    }
    bool ok = false;
    uint16_t *frame = NULL;
    uint8_t *work = NULL;
    size_t frame_bytes = (size_t)copy.w * (size_t)copy.h * sizeof(uint16_t);

    if (frame_bytes != 0 && frame_bytes <= PHOTO_FRAME_MAX_BYTES) {
        frame = lv_malloc(frame_bytes);
        work = lv_malloc(SHOWROOM_PHOTO_JPEG_WORK_BYTES);
        if (frame != NULL && work != NULL &&
            showroom_photo_jpeg_decode(
                copy.jpeg, copy.jpeg_len, copy.w, copy.h, frame,
                work, SHOWROOM_PHOTO_JPEG_WORK_BYTES)) {
            showroom_photo_draw_marks(frame, copy.w, copy.h, &copy);
            ok = true;
        }
    }
    int32_t w = copy.w;
    int32_t h = copy.h;
    bool has_focus = copy.has_focus;
    int32_t focus_x = copy.focus_x;
    uint32_t generation = copy.generation;
    lv_free(work);
    showroom_photo_copy_free(&copy);

    if (!ok) {
        lv_free(frame);
        return false;
    }

    photo_slot_drop_frame(slot);
    slot->rgb565 = frame;
    slot->w = w;
    slot->h = h;
    slot->has_focus = has_focus;
    slot->focus_x = focus_x;
    slot->generation = generation;
    snprintf(slot->key, sizeof(slot->key), "%s", key);
    slot->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    slot->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    slot->dsc.header.flags = 0;
    slot->dsc.header.w = (uint32_t)w;
    slot->dsc.header.h = (uint32_t)h;
    slot->dsc.header.stride = (uint32_t)w * 2U;
    slot->dsc.data_size = (uint32_t)frame_bytes;
    slot->dsc.data = (const uint8_t *)frame;
    slot->loaded = true;
    return true;
}

/* Build or reuse the focus-cropped thumbnail sized to box_w x box_h. */
static void photo_slot_prepare_thumb(
    photo_slot_t *slot, int32_t box_w, int32_t box_h)
{
    if (!slot->loaded || slot->rgb565 == NULL) {
        return;
    }
    if (box_w <= 0 || box_h <= 0) {
        box_w = PHOTO_FALLBACK_W;
        box_h = PHOTO_FALLBACK_H;
    }
    if (slot->thumb_rgb565 != NULL &&
        slot->thumb_box_w == box_w && slot->thumb_box_h == box_h) {
        return;
    }

    struct showroom_photo_crop crop;
    if (!showroom_photo_calc_crop(
            slot->w, slot->h, slot->has_focus, slot->focus_x,
            box_w, box_h, &crop)) {
        return;
    }

    size_t thumb_bytes =
        (size_t)crop.dst_w * (size_t)crop.dst_h * sizeof(uint16_t);
    uint16_t *thumb = lv_malloc(thumb_bytes);
    if (thumb == NULL) {
        return;
    }
    showroom_photo_scale_crop(slot->rgb565, slot->w, slot->h, &crop, thumb);

    lv_image_set_src(slot->img, NULL);
    if (slot->thumb_rgb565 != NULL) {
        lv_free(slot->thumb_rgb565);
    }
    slot->thumb_rgb565 = thumb;
    slot->thumb_box_w = box_w;
    slot->thumb_box_h = box_h;
    slot->thumb_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    slot->thumb_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    slot->thumb_dsc.header.flags = 0;
    slot->thumb_dsc.header.w = (uint32_t)crop.dst_w;
    slot->thumb_dsc.header.h = (uint32_t)crop.dst_h;
    slot->thumb_dsc.header.stride = (uint32_t)crop.dst_w * 2U;
    slot->thumb_dsc.data_size = (uint32_t)thumb_bytes;
    slot->thumb_dsc.data = (const uint8_t *)thumb;
}

static bool result_is_motion(const struct showroom_snapshot *snap)
{
    const char *mode =
        snap->result_mode[0] ? snap->result_mode : snap->run_mode;
    return strcmp(mode, "motion") == 0;
}

static bool result_shows_photos(const struct showroom_snapshot *snap)
{
    const char *mode =
        snap->result_mode[0] ? snap->result_mode : snap->run_mode;
    return strcmp(mode, "light") == 0 || strcmp(mode, "motion") == 0;
}

/* F2: distinguish unrecognised motion postures from missing photo delivery. */
static const char *photo_missing_text(
    const struct showroom_snapshot *snap, bool is_motion, size_t idx)
{
    if (snap->count_error > 0 || snap->result_kind == SHOWROOM_RESULT_ABORTED) {
        /* The round broke off, so there may never have been a shot to send. */
        return "没有图片";
    }
    if (!is_motion || snap->result_kind == SHOWROOM_RESULT_PASS) {
        return "照片未收到";
    }
    bool stand_failed = false;
    bool sit_failed = false;
    bool other_failed = false;
    for (uint8_t i = 0; i < snap->failed_count; i++) {
        const char *k = snap->failed[i].key;
        if (strcmp(k, SHOWROOM_PHOTO_KEY_STAND) == 0) {
            stand_failed = true;
        } else if (strcmp(k, SHOWROOM_PHOTO_KEY_SIT) == 0) {
            sit_failed = true;
        } else {
            other_failed = true;
        }
    }
    if (idx == 0) {
        if (stand_failed || (!sit_failed && other_failed)) {
            return "没识别到站立";
        }
        return "照片未收到";
    }
    if (sit_failed || stand_failed || other_failed) {
        return "没识别到坐下";
    }
    return "照片未收到";
}

/*
 * Bring the thumbnails in line with the photo store and current box geometry.
 */
static void sync_photo_slots_locked(void)
{
    size_t mode_idx = s_last_result_is_motion ? 1U : 0U;
    for (size_t i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        photo_slot_t *slot = &s_ui.photo_slots[i];
        const char *key = k_photo_keys[mode_idx][i];
        lv_label_set_text(slot->badge_lbl, k_photo_labels[mode_idx][i]);
        lv_label_set_text(slot->missing, s_last_missing_text[i]);

        uint32_t generation = showroom_photo_store_generation(key);
        bool present = showroom_photo_store_has(key);
        bool key_changed = slot->loaded && strcmp(slot->key, key) != 0;

        if (!present) {
            if (slot->loaded) {
                photo_slot_drop_frame(slot);
            }
            slot->generation = generation;
        } else if (!slot->loaded || key_changed || slot->generation != generation) {
            /* Drop any previous round/mode frame first so decode failure or OOM
             * can never leave an older photo on screen. */
            if (slot->loaded) {
                photo_slot_drop_frame(slot);
            }
            if (!photo_slot_load(slot, key)) {
                slot->generation = generation;
            }
        }

        if (slot->loaded) {
            int32_t bw = lv_obj_get_width(slot->box);
            int32_t bh = lv_obj_get_height(slot->box);
            photo_slot_prepare_thumb(slot, bw, bh);
            if (slot->thumb_rgb565 != NULL) {
                lv_obj_set_size(
                    slot->img,
                    (int32_t)slot->thumb_dsc.header.w,
                    (int32_t)slot->thumb_dsc.header.h);
                lv_image_set_inner_align(slot->img, LV_IMAGE_ALIGN_CENTER);
                lv_image_set_src(slot->img, &slot->thumb_dsc);
            } else {
                lv_obj_set_size(slot->img, lv_pct(100), lv_pct(100));
                lv_image_set_inner_align(slot->img, LV_IMAGE_ALIGN_CONTAIN);
                lv_image_set_src(slot->img, &slot->dsc);
            }
            lv_obj_center(slot->img);
            set_pane_visible(slot->missing, false);
            set_pane_visible(slot->img, true);
        } else {
            set_pane_visible(slot->img, false);
            set_pane_visible(slot->missing, true);
        }
    }
}

/* ── Enlarged photo ───────────────────────────────────────────────────────── */

/* Close the enlarged view. Caller holds the LVGL lock. */
static void close_zoom_locked(void)
{
    if (s_ui.zoom_modal != NULL) {
        lv_obj_delete(s_ui.zoom_modal);
        s_ui.zoom_modal = NULL;
    }
    s_ui.zoom_img = NULL;
    s_ui.zoom_slot = -1;
}

static void on_zoom_clicked(lv_event_t *e)
{
    (void)e;
    close_zoom_locked();
}

/* Open one photo enlarged. Caller holds the LVGL lock. */
static void open_zoom_locked(size_t idx)
{
    photo_slot_t *slot = &s_ui.photo_slots[idx];
    if (!slot->loaded || s_ui.root == NULL) {
        return;
    }
    close_zoom_locked();

    /* A modal over the whole tile; a tap anywhere on it goes back. */
    lv_obj_t *modal = lv_obj_create(lv_layer_top());
    s_ui.zoom_modal = modal;
    lv_obj_remove_flag(modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(modal, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(modal, lv_color_hex(PHOTO_COLOR_BG), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(modal, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(modal, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(modal, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(modal, 22, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(modal, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        modal, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(modal, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(modal, on_zoom_clicked, LV_EVENT_CLICKED, NULL);

    size_t mode_idx = s_last_result_is_motion ? 1U : 0U;
    (void)page_create_label(
        modal, k_photo_labels[mode_idx][idx], UI_FONT_ZH_TITLE,
        lv_color_hex(UI_COLOR_TEXT_PRIMARY));

    lv_obj_t *frame = lv_obj_create(modal);
    style_clear_box(frame);
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(frame, PHOTO_ZOOM_W, PHOTO_ZOOM_H);
    lv_obj_set_style_bg_color(frame, lv_color_hex(PHOTO_COLOR_FRAME), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(frame, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_clip_corner(frame, true, LV_PART_MAIN | LV_STATE_DEFAULT);

    /* The enlarged view draws straight from the same decoded frame as the
     * thumbnail, so both always show the same pixels. */
    lv_obj_t *img = lv_image_create(frame);
    s_ui.zoom_img = img;
    lv_obj_remove_flag(img, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(img, lv_pct(100), lv_pct(100));
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CONTAIN);
    lv_image_set_src(img, &slot->dsc);

    (void)page_create_label(
        modal, "点一下返回", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    s_ui.zoom_slot = (int8_t)idx;
}

/* The enlarged photo must never outlive the frame it shows. */
static void refresh_zoom_locked(void)
{
    if (s_ui.zoom_slot < 0) {
        return;
    }
    const photo_slot_t *slot = &s_ui.photo_slots[(size_t)s_ui.zoom_slot];
    if (!slot->loaded || s_ui.zoom_img == NULL) {
        close_zoom_locked();
    } else {
        lv_image_set_src(s_ui.zoom_img, &slot->dsc);
    }
}

static void on_photo_clicked(lv_event_t *e)
{
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    if (idx < SHOWROOM_PHOTO_SLOT_COUNT) {
        open_zoom_locked(idx);
    }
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

static lv_obj_t *create_dot(lv_obj_t *parent)
{
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(dot, 14, 14);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    return dot;
}

static lv_obj_t *create_wrapped_label(
    lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *lbl = page_create_label(parent, "", font, lv_color_hex(color));
    lv_obj_set_width(lbl, lv_pct(100));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    return lbl;
}

static void build_idle_view(lv_obj_t *parent)
{
    s_ui.view_idle = create_state_pane(parent);

    s_ui.idle_title_lbl = create_wrapped_label(
        s_ui.view_idle, UI_FONT_ZH_TITLE, UI_COLOR_TEXT_PRIMARY);
    s_ui.idle_meta_lbl = create_wrapped_label(
        s_ui.view_idle, UI_FONT_ZH_BODY, UI_COLOR_TEXT_MUTED);

    for (int i = 0; i < SHOWROOM_DEVICE_MAX; i++) {
        lv_obj_t *cell = page_create_card(s_ui.view_idle, false);
        lv_obj_set_size(cell, lv_pct(100), 44);
        lv_obj_set_style_pad_ver(cell, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_hor(cell, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(
            cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(cell, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);
        s_ui.idle_cells[i] = cell;
        s_ui.idle_dots[i] = create_dot(cell);
        s_ui.idle_names[i] = page_create_label(
            cell, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
        lv_obj_set_flex_grow(s_ui.idle_names[i], 1);
        s_ui.idle_msgs[i] = page_create_label(
            cell, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    }

    s_ui.idle_err_card = page_create_card(s_ui.view_idle, false);
    lv_obj_set_width(s_ui.idle_err_card, lv_pct(100));
    lv_obj_set_height(s_ui.idle_err_card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_ui.idle_err_card, lv_color_hex(0x3B1A1A), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(s_ui.idle_err_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.idle_err_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.idle_err_lbl = create_wrapped_label(
        s_ui.idle_err_card, UI_FONT_ZH_BODY, 0xFFCDD2);
    lv_obj_add_flag(s_ui.idle_err_card, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *spacer = lv_obj_create(s_ui.view_idle);
    style_clear_box(spacer);
    lv_obj_set_width(spacer, lv_pct(100));
    lv_obj_set_flex_grow(spacer, 1);

    lv_obj_t *btn = create_action_btn(
        s_ui.view_idle, "重新自检", SHOWROOM_COLOR_ACTION, UI_FONT_ZH_TITLE, 58, NULL);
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
        card, "正在自检…", UI_FONT_ZH_HERO, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    (void)page_create_label(
        card, "检查灯光鸭子 " SHOWROOM_LIGHT_DUCK " 和两台相机", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
}

static void build_zone_row(lv_obj_t *parent, zone_row_t *zone)
{
    zone->card = page_create_card(parent, false);
    lv_obj_set_width(zone->card, lv_pct(100));
    lv_obj_set_flex_grow(zone->card, 1);
    lv_obj_set_style_pad_ver(zone->card, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(zone->card, 18, LV_PART_MAIN | LV_STATE_DEFAULT);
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
        zone->card, "开始", SHOWROOM_COLOR_ACTION, UI_FONT_ZH_TITLE, 96, &zone->start_lbl);
    lv_obj_set_width(zone->start_btn, 116);
    lv_obj_add_event_cb(
        zone->start_btn, on_zone_start_clicked, LV_EVENT_CLICKED, zone);
    lv_obj_add_flag(zone->card, LV_OBJ_FLAG_HIDDEN);
}

static void build_ready_view(lv_obj_t *parent)
{
    s_ui.view_ready = create_state_pane(parent);

    (void)page_create_label(
        s_ui.view_ready, "请选择检测项目", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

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
    }

    const zone_text_t *text = zone_text_for_mode(mode->key);
    char name[sizeof(mode->label)];
    showroom_format_mode_name(snap, mode->key, name, sizeof(name));
    lv_label_set_text(zone->title_lbl, name);
    set_pane_visible(zone->guide_lbl, text != NULL);
    if (text != NULL) {
        char guide[128];
        format_zone_guide(text, guide, sizeof(guide));
        lv_label_set_text(zone->guide_lbl, guide);
    }

    char status[96];
    uint32_t color = UI_COLOR_TEXT_MUTED;
    if (!mode->ok) {
        color = SHOWROOM_TEXT_FAIL;
        showroom_format_device_problem(mode->msg, status, sizeof(status));
    } else if (mode->eta_s > 0) {
        snprintf(status, sizeof(status), "约 %d 秒", (int)mode->eta_s);
    } else {
        status[0] = '\0';
    }
    lv_label_set_text(zone->status_lbl, status);
    lv_obj_set_style_text_color(
        zone->status_lbl, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_label_set_text(zone->start_lbl, mode->ok ? "开始" : "不可用");
    lv_obj_set_state(zone->start_btn, LV_STATE_DISABLED, !mode->ok);
}

static void build_running_view(lv_obj_t *parent)
{
    s_ui.view_running = create_state_pane(parent);

    /* What is being tested and how far it got */
    lv_obj_t *head = page_create_card(s_ui.view_running, false);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_set_height(head, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(head, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(head, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(head, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *head_row = lv_obj_create(head);
    style_clear_box(head_row);
    lv_obj_set_size(head_row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        head_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_ui.run_mode_lbl = page_create_label(
        head_row, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.run_step_meta_lbl = page_create_label(
        head_row, "", UI_FONT_ZH_BODY, lv_color_hex(SHOWROOM_COLOR_INFO));

    s_ui.run_progress = lv_bar_create(head);
    lv_obj_set_size(s_ui.run_progress, lv_pct(100), 8);
    lv_obj_set_style_bg_color(
        s_ui.run_progress, lv_color_hex(UI_COLOR_TRACK_MUTED), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.run_progress, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(
        s_ui.run_progress, lv_color_hex(SHOWROOM_COLOR_INFO), LV_PART_INDICATOR);

    /* Current step; centered and large so a visitor 1 m away reads it at a glance */
    lv_obj_t *step_card = page_create_card(s_ui.view_running, false);
    lv_obj_set_width(step_card, lv_pct(100));
    lv_obj_set_flex_grow(step_card, 1);
    lv_obj_set_style_pad_all(step_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(step_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(
        step_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(step_card, 12, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.run_step_lbl = create_wrapped_label(
        step_card, UI_FONT_ZH_HERO, UI_COLOR_TEXT_PRIMARY);
    s_ui.run_say_lbl = create_wrapped_label(step_card, UI_FONT_ZH_BODY, 0xE0E0E0);
    s_ui.run_hint_lbl = create_wrapped_label(
        step_card, UI_FONT_ZH_BODY, SHOWROOM_COLOR_INFO);
    lv_obj_set_style_text_align(
        s_ui.run_step_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(
        s_ui.run_say_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(
        s_ui.run_hint_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);

    /* Appears the moment a step fails, before the round ends */
    s_ui.run_fail_card = page_create_card(s_ui.view_running, false);
    lv_obj_set_width(s_ui.run_fail_card, lv_pct(100));
    lv_obj_set_height(s_ui.run_fail_card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(
        s_ui.run_fail_card, lv_color_hex(0x3B1A1A), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(s_ui.run_fail_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.run_fail_card, 16, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.run_fail_lbl = create_wrapped_label(
        s_ui.run_fail_card, UI_FONT_ZH_BODY, SHOWROOM_TEXT_FAIL);
    lv_obj_add_flag(s_ui.run_fail_card, LV_OBJ_FLAG_HIDDEN);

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
        timer_box, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.run_counts_lbl = page_create_label(
        timer_box, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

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
        card, "正在复位…", UI_FONT_ZH_HERO, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    (void)page_create_label(
        card, "正在收尾，请稍候", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
}

/* One thumbnail slot: fills its half of the photo row, with a translucent
 * corner badge overlaid at bottom-left so zero vertical rows are wasted. */
static void build_photo_slot(lv_obj_t *row, photo_slot_t *slot, size_t idx)
{
    slot->box = lv_obj_create(row);
    style_clear_box(slot->box);
    lv_obj_set_flex_grow(slot->box, 1);
    lv_obj_set_height(slot->box, lv_pct(100));
    lv_obj_set_style_radius(slot->box, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_clip_corner(slot->box, true, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(slot->box, lv_color_hex(PHOTO_COLOR_BG), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(slot->box, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(slot->box, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(slot->box, lv_color_hex(PHOTO_COLOR_FRAME), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(slot->box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(slot->box, on_photo_clicked, LV_EVENT_CLICKED, (void *)idx);

    slot->missing = page_create_label(
        slot->box, "照片未收到", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_obj_set_width(slot->missing, lv_pct(90));
    lv_label_set_long_mode(slot->missing, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(
        slot->missing, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_center(slot->missing);

    slot->img = lv_image_create(slot->box);
    lv_obj_remove_flag(slot->img, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(slot->img);
    lv_obj_add_flag(slot->img, LV_OBJ_FLAG_HIDDEN);

    slot->badge = lv_obj_create(slot->box);
    style_clear_box(slot->badge);
    lv_obj_remove_flag(slot->badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(slot->badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(slot->badge, lv_color_hex(0x0A0E12), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(slot->badge, 190, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_radius(slot->badge, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(slot->badge, 3, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(slot->badge, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_align(slot->badge, LV_ALIGN_BOTTOM_LEFT, 8, -8);

    slot->badge_lbl = page_create_label(
        slot->badge, k_photo_labels[0][idx], UI_FONT_ZH_BODY,
        lv_color_hex(UI_COLOR_TEXT_PRIMARY));
}

static void build_result_view(lv_obj_t *parent)
{
    s_ui.view_result = create_state_pane(parent);
    lv_obj_set_style_pad_row(s_ui.view_result, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    /* Unified single-row result banner shared by light and motion (F7). */
    s_ui.res_banner = page_create_card(s_ui.view_result, false);
    lv_obj_set_width(s_ui.res_banner, lv_pct(100));
    lv_obj_set_height(s_ui.res_banner, 54);
    lv_obj_set_style_pad_ver(s_ui.res_banner, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.res_banner, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(s_ui.res_banner, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(s_ui.res_banner, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        s_ui.res_banner, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_ui.res_icon_lbl = page_create_label(
        s_ui.res_banner, "", UI_FONT_VALUE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.res_text_col = lv_obj_create(s_ui.res_banner);
    style_clear_box(s_ui.res_text_col);
    lv_obj_set_flex_grow(s_ui.res_text_col, 1);
    lv_obj_set_height(s_ui.res_text_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_ui.res_text_col, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        s_ui.res_text_col, LV_FLEX_ALIGN_SPACE_BETWEEN,
        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_ui.res_text_col, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    s_ui.res_badge_lbl = page_create_label(
        s_ui.res_text_col, "", UI_FONT_ZH_TITLE, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    s_ui.res_meta_lbl = page_create_label(
        s_ui.res_text_col, "", UI_FONT_ZH_BODY, lv_color_hex(0xF5F5F5));

    /* Judged photos: take all remaining height above reasons & buttons (F4/F6). */
    s_ui.res_photo_row = lv_obj_create(s_ui.view_result);
    style_clear_box(s_ui.res_photo_row);
    lv_obj_set_width(s_ui.res_photo_row, lv_pct(100));
    lv_obj_set_flex_grow(s_ui.res_photo_row, 1);
    lv_obj_set_style_min_height(
        s_ui.res_photo_row, PHOTO_MIN_H, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(s_ui.res_photo_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        s_ui.res_photo_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_ui.res_photo_row, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    for (size_t i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        build_photo_slot(s_ui.res_photo_row, &s_ui.photo_slots[i], i);
    }

    /* Reasons card: hidden on PASS (F4), content-sized up to max_height on FAIL/NA (F6). */
    s_ui.res_failed_list = page_create_card(s_ui.view_result, false);
    lv_obj_set_width(s_ui.res_failed_list, lv_pct(100));
    lv_obj_set_height(s_ui.res_failed_list, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(
        s_ui.res_failed_list, PHOTO_REASON_MAXH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_add_flag(s_ui.res_failed_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_ui.res_failed_list, LV_DIR_VER);
    lv_obj_set_flex_flow(s_ui.res_failed_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(s_ui.res_failed_list, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(s_ui.res_failed_list, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(s_ui.res_failed_list, 2, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.res_btn_row = lv_obj_create(s_ui.view_result);
    style_clear_box(s_ui.res_btn_row);
    lv_obj_set_width(s_ui.res_btn_row, lv_pct(100));
    lv_obj_set_height(s_ui.res_btn_row, 52);
    lv_obj_set_flex_flow(s_ui.res_btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_ui.res_btn_row, 10, LV_PART_MAIN | LV_STATE_DEFAULT);

    s_ui.res_retry_btn = create_action_btn(
        s_ui.res_btn_row, "再测一次", SHOWROOM_COLOR_ACTION, UI_FONT_ZH_TITLE, 52, NULL);
    lv_obj_set_flex_grow(s_ui.res_retry_btn, 1);
    lv_obj_add_event_cb(s_ui.res_retry_btn, on_retry_clicked, LV_EVENT_CLICKED, NULL);

    s_ui.res_reset_btn = create_action_btn(
        s_ui.res_btn_row, "返回", SHOWROOM_COLOR_SECONDARY, UI_FONT_ZH_TITLE, 52, NULL);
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
        card, "检测已锁定", UI_FONT_ZH_HERO, lv_color_hex(0xFF8A80));
    s_ui.locked_err_lbl = page_create_label(
        card, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_PRIMARY));
    lv_obj_set_width(s_ui.locked_err_lbl, lv_pct(100));
    lv_obj_set_style_text_align(s_ui.locked_err_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_label_set_long_mode(s_ui.locked_err_lbl, LV_LABEL_LONG_WRAP);

    (void)page_create_label(
        card, "在第三屏「系统维护」解除锁定", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));
}

/* ── Snapshot application (caller holds LVGL lock) ───────────────────────── */

static uint32_t compute_failed_hash(const struct showroom_snapshot *snap)
{
    uint32_t h = 2166136261U ^ (uint32_t)snap->failed_count;
    for (uint8_t i = 0; i < snap->failed_count; i++) {
        for (const char *p = snap->failed[i].label; *p; p++) {
            h = (h ^ (uint8_t)*p) * 16777619U;
        }
        h = (h ^ (uint8_t)snap->failed[i].result[0]) * 16777619U;
        for (const char *p = snap->failed[i].reason; *p; p++) {
            h = (h ^ (uint8_t)*p) * 16777619U;
        }
    }
    return h;
}

static void apply_idle_locked(const struct showroom_snapshot *snap)
{
    struct showroom_device_view devices[SHOWROOM_DEVICE_MAX];
    size_t count = showroom_list_devices(snap, devices);
    bool device_failed = false;
    for (size_t i = 0; i < SHOWROOM_DEVICE_MAX; i++) {
        set_pane_visible(s_ui.idle_cells[i], i < count);
        if (i >= count) {
            continue;
        }
        bool ok = devices[i].item->ok;
        device_failed = device_failed || !ok;
        lv_label_set_text(s_ui.idle_names[i], devices[i].name);
        lv_label_set_text(s_ui.idle_msgs[i], ok ? "正常" : "异常");
        lv_obj_set_style_text_color(
            s_ui.idle_msgs[i],
            lv_color_hex(ok ? UI_COLOR_TEXT_MUTED : SHOWROOM_TEXT_FAIL),
            LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(
            s_ui.idle_dots[i], lv_color_hex(ok ? SHOWROOM_TEXT_OK : SHOWROOM_TEXT_FAIL),
            LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    if (!snap->has_state) {
        lv_label_set_text(s_ui.idle_title_lbl, "等待控制器状态");
        lv_label_set_text(s_ui.idle_meta_lbl, "");
    } else if (device_failed || snap->has_error) {
        lv_label_set_text(s_ui.idle_title_lbl, "设备未就绪");
        lv_label_set_text(s_ui.idle_meta_lbl, "会自动重试，详细原因见第三屏「系统维护」");
    } else {
        lv_label_set_text(s_ui.idle_title_lbl, "等待自检");
        lv_label_set_text(s_ui.idle_meta_lbl, "");
    }

    /* The rows already name failed devices; only show what they cannot. */
    bool show_error = snap->has_error && snap->error_msg[0] != '\0' && !device_failed;
    set_pane_visible(s_ui.idle_err_card, show_error);
    if (show_error) {
        lv_label_set_text(s_ui.idle_err_lbl, snap->error_msg);
    }
}

static void apply_running_locked(const struct showroom_snapshot *snap)
{
    char name[48];
    showroom_format_mode_name(snap, snap->run_mode, name, sizeof(name));
    const char *stage = snap->stage_label[0] ? snap->stage_label : snap->stage_key;
    lv_label_set_text_fmt(
        s_ui.run_mode_lbl, "%s%s%s", name, stage[0] ? " · " : "", stage);

    char meta[64];
    int n = snprintf(meta, sizeof(meta), "第 %d/%d 步",
                     (int)snap->step_idx, (int)snap->step_total);
    if (snap->step_cam[0] != '\0') {
        snprintf(meta + n, sizeof(meta) - (size_t)n, " · 相机%s", snap->step_cam);
    }
    lv_label_set_text(s_ui.run_step_meta_lbl, meta);
    lv_bar_set_range(s_ui.run_progress, 0, snap->step_total > 0 ? snap->step_total : 1);
    lv_bar_set_value(s_ui.run_progress, snap->step_idx, LV_ANIM_OFF);

    lv_label_set_text(
        s_ui.run_step_lbl, snap->step_label[0] ? snap->step_label : snap->step_key);
    set_pane_visible(s_ui.run_say_lbl, snap->step_say[0] != '\0');
    lv_label_set_text(s_ui.run_say_lbl, snap->step_say);
    const zone_text_t *zone = zone_text_for_mode(snap->run_mode);
    bool visitor_acts = zone != NULL && zone->run_hint != NULL;
    lv_obj_set_style_text_font(
        s_ui.run_say_lbl, visitor_acts ? UI_FONT_ZH_TITLE : UI_FONT_ZH_BODY,
        LV_PART_MAIN | LV_STATE_DEFAULT);
    set_pane_visible(s_ui.run_hint_lbl, visitor_acts);
    if (visitor_acts) {
        lv_label_set_text(s_ui.run_hint_lbl, zone->run_hint);
    }

    /* Newest failure; the step event can arrive before the counts catch up */
    int32_t failed = 0;
    for (uint8_t i = 0; i < snap->failed_count; i++) {
        failed += strcmp(snap->failed[i].result, "FAIL") == 0;
    }
    if (failed < snap->count_fail) {
        failed = snap->count_fail;
    }
    set_pane_visible(s_ui.run_fail_card, snap->failed_count > 0);
    if (snap->failed_count > 0) {
        const struct showroom_failed_item *item = &snap->failed[snap->failed_count - 1];
        char reason[96];
        showroom_format_reason(item, reason, sizeof(reason));
        lv_label_set_text_fmt(
            s_ui.run_fail_lbl, "× %s（%s）", reason, item->label[0] ? item->label : item->key);
        lv_obj_set_style_text_color(
            s_ui.run_fail_lbl, lv_color_hex(step_result_text_color(item->result)),
            LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    int elapsed = (int)(snap->elapsed_s + 0.5f);
    if (snap->eta_s > elapsed) {
        lv_label_set_text_fmt(
            s_ui.run_timer_lbl, "已用 %d 秒，约 %d 秒", elapsed, (int)snap->eta_s);
    } else {
        lv_label_set_text_fmt(s_ui.run_timer_lbl, "已用 %d 秒", elapsed);
    }
    lv_label_set_text_fmt(
        s_ui.run_counts_lbl, "通过 %d · 未通过 %d", (int)snap->count_pass, (int)failed);
    lv_obj_set_style_text_color(
        s_ui.run_counts_lbl, lv_color_hex(failed > 0 ? SHOWROOM_TEXT_FAIL : UI_COLOR_TEXT_MUTED),
        LV_PART_MAIN | LV_STATE_DEFAULT);
}

/* Consistent compact shell density for RESULT (both light and motion — F7)
 * so header, banner, photos, and buttons never jump between modes. */
static void apply_shell_density_locked(bool result_mode)
{
    if (s_ui.header != NULL) {
        lv_obj_set_height(s_ui.header, result_mode ? 76 : UI_HEADER_HEIGHT);
        /* Keeps the title level with the gear and Wi-Fi icons. */
        lv_obj_set_style_pad_top(
            s_ui.header, result_mode ? 8 : 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    }
    if (s_ui.root != NULL) {
        lv_obj_set_style_pad_top(
            s_ui.root, result_mode ? 0 : UI_PAGE_PAD_TOP, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_bottom(
            s_ui.root, result_mode ? 12 : 18, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_hor(
            s_ui.root, result_mode ? 14 : UI_PAGE_PAD_X, LV_PART_MAIN | LV_STATE_DEFAULT);
    }
}

static void apply_result_locked(const struct showroom_snapshot *snap)
{
    const char *rmode = snap->result_mode[0] ? snap->result_mode : snap->run_mode;
    snprintf(s_last_result_mode, sizeof(s_last_result_mode), "%s", rmode);
    bool show_photos = result_shows_photos(snap);
    bool is_motion = result_is_motion(snap);
    s_last_result_is_motion = is_motion;
    apply_shell_density_locked(true);

    for (size_t i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        snprintf(
            s_last_missing_text[i], sizeof(s_last_missing_text[i]), "%s",
            photo_missing_text(snap, is_motion, i));
    }

    uint32_t bg = SHOWROOM_COLOR_FAULT;
    const char *title = "结果未知";
    const char *icon = LV_SYMBOL_WARNING;
    switch (snap->result_kind) {
        case SHOWROOM_RESULT_PASS:
            bg = SHOWROOM_COLOR_OK;
            title = "通过";
            icon = LV_SYMBOL_OK;
            break;
        case SHOWROOM_RESULT_FAIL:
            bg = SHOWROOM_COLOR_FAIL;
            title = "未通过";
            icon = LV_SYMBOL_CLOSE;
            break;
        case SHOWROOM_RESULT_INCOMPLETE:
            /* A broken device is not something the visitor can retry away. */
            if (snap->count_error > 0) {
                title = "设备异常，检测中断";
            } else {
                bg = SHOWROOM_COLOR_WARN;
                title = showroom_needs_site_check(snap)
                    ? "没测成，请检查现场" : "没测完，请再试一次";
            }
            break;
        case SHOWROOM_RESULT_ABORTED:
            title = "已中止";
            icon = LV_SYMBOL_STOP;
            break;
        default:
            break;
    }
    lv_obj_set_style_bg_color(
        s_ui.res_banner, lv_color_hex(bg), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_label_set_text(s_ui.res_icon_lbl, icon);
    lv_label_set_text(s_ui.res_badge_lbl, title);

    const char *short_mode = is_motion ? "动作" : "灯光";
    float dur = snap->result_duration_s > 0.0f ? snap->result_duration_s : snap->elapsed_s;
    int dur_s = (int)(dur + 0.5f);
    if (snap->result_kind == SHOWROOM_RESULT_PASS) {
        /* F4: fold "N 个步骤全部通过" into the result banner so photos fill the middle. */
        lv_label_set_text_fmt(
            s_ui.res_meta_lbl, "%s · %d 个步骤全部通过 · %d 秒",
            short_mode, (int)snap->count_pass, dur_s);
    } else {
        lv_label_set_text_fmt(s_ui.res_meta_lbl, "%s · %d 秒", short_mode, dur_s);
    }

    bool show_reasons = (snap->result_kind != SHOWROOM_RESULT_PASS) &&
                        (snap->failed_count > 0 || snap->count_pass > 0);
    set_pane_visible(s_ui.res_failed_list, show_reasons);
    set_pane_visible(s_ui.res_photo_row, show_photos);

    uint32_t hash = compute_failed_hash(snap) ^ ((uint32_t)snap->count_pass << 8) ^
                    (uint32_t)snap->result_kind ^ (show_reasons ? (1U << 31) : 0U);
    if (hash != s_last_failed_hash) {
        s_last_failed_hash = hash;
        lv_obj_clean(s_ui.res_failed_list);
        if (show_reasons) {
            for (uint8_t i = 0; i < snap->failed_count; i++) {
                const struct showroom_failed_item *item = &snap->failed[i];
                char reason[96];
                showroom_format_reason(item, reason, sizeof(reason));
                /* Consecutive steps often fail for one cause: say it once */
                bool same_cause = i > 0 && strcmp(item[-1].reason, item->reason) == 0 &&
                                  strcmp(item[-1].result, item->result) == 0;
                if (!same_cause) {
                    lv_obj_t *what = create_wrapped_label(
                        s_ui.res_failed_list, UI_FONT_ZH_TITLE,
                        step_result_text_color(item->result));
                    lv_label_set_text(what, reason);
                }
                lv_obj_t *where = create_wrapped_label(
                    s_ui.res_failed_list, UI_FONT_ZH_BODY, 0xE0E0E0);
                lv_label_set_text_fmt(
                    where, "步骤「%s」%s", item->label[0] ? item->label : item->key,
                    showroom_step_result_text(item->result));
                lv_obj_set_style_pad_bottom(
                    where, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
            }
            if (snap->count_pass > 0) {
                lv_obj_t *summary = create_wrapped_label(
                    s_ui.res_failed_list, UI_FONT_ZH_BODY, UI_COLOR_TEXT_MUTED);
                lv_label_set_text_fmt(summary, "另有 %d 个步骤通过", (int)snap->count_pass);
            }
        }
    }

    /* Resolve Flex geometry first so photo slots know their exact height
     * (tall on PASS, adaptive on FAIL/NA) before generating focus crops. */
    lv_obj_update_layout(s_ui.root);
    sync_photo_slots_locked();
    refresh_zoom_locked();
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
    if (snap->offline_overlay) {
        const char *title = "控制器离线";
        const char *msg = "请检查控制器服务是否运行";
        if (!snap->mqtt_connected) {
            title = "面板未连接";
            msg = "请检查 Wi-Fi 和 MQTT 设置";
        } else if (snap->runner_online) {
            title = "控制器没有响应";
            msg = "检测中断，请稍候或检查控制器";
        }
        lv_label_set_text(s_ui.offline_title_lbl, title);
        lv_label_set_text(s_ui.offline_msg_lbl, msg);
    }

    /* An enlarged photo and decoded RGB565 frames only belong on RESULT. */
    if (snap->state != SHOWROOM_STATE_RESULT) {
        apply_shell_density_locked(false);
        close_zoom_locked();
        for (size_t i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
            if (s_ui.photo_slots[i].loaded) {
                photo_slot_drop_frame(&s_ui.photo_slots[i]);
            }
        }
    }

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

    if (active == SHOWROOM_STATE_IDLE) {
        apply_idle_locked(snap);
    } else if (active == SHOWROOM_STATE_RUNNING) {
        apply_running_locked(snap);
    } else if (active == SHOWROOM_STATE_RESULT) {
        apply_result_locked(snap);
    } else if (active == SHOWROOM_STATE_LOCKED) {
        lv_label_set_text(
            s_ui.locked_err_lbl,
            snap->error_msg[0] ? snap->error_msg : "设备连续异常，请联系技术人员");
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

/* A judged photo arrived, was replaced, or the round changed. */
static void on_showroom_photo_event(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    (void)event_data;
    if (id != VIEW_EVENT_SHOWROOM_PHOTO || s_ui.root == NULL) {
        return;
    }
    lv_port_sem_take();
    if (s_last_state == SHOWROOM_STATE_RESULT) {
        sync_photo_slots_locked();
    }
    refresh_zoom_locked();
    lv_port_sem_give();
}

void showroom_ui_open_zoom(int slot)
{
    lv_port_sem_take();
    if (slot >= 0 && slot < SHOWROOM_PHOTO_SLOT_COUNT) {
        open_zoom_locked((size_t)slot);
    }
    lv_port_sem_give();
}

void page_showroom_create(lv_obj_t *tile)
{
    if (tile == NULL) {
        ESP_LOGE(TAG, "showroom tile is NULL");
        return;
    }

    memset(&s_ui, 0, sizeof(s_ui));
    s_last_failed_hash = 0xFFFFFFFFU;
    s_ui.zoom_slot = -1;

    lv_obj_t *content = page_create_shell(tile, "展厅质检");
    if (content == NULL) {
        return;
    }

    /* Use Chinese font for the header title label (first child of header) */
    lv_obj_t *shell = lv_obj_get_parent(content);
    lv_obj_t *header = lv_obj_get_child(shell, 0);
    s_ui.header = header;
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

    s_ui.offline_title_lbl = page_create_label(
        off_card, "", UI_FONT_ZH_TITLE, lv_color_hex(SHOWROOM_TEXT_FAIL));
    s_ui.offline_msg_lbl = page_create_label(
        off_card, "", UI_FONT_ZH_BODY, lv_color_hex(UI_COLOR_TEXT_MUTED));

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
    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_SHOWROOM_PHOTO, on_showroom_photo_event, NULL) ? ESP_OK : ESP_FAIL);
    s_subscribed = true;
}
