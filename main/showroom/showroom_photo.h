#ifndef SHOWROOM_PHOTO_H
#define SHOWROOM_PHOTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Judged photos travel as one JSON header line + a baseline JPEG. */
#define SHOWROOM_PHOTO_MAX_BYTES        (40 * 1024)
#define SHOWROOM_PHOTO_HEADER_MAX_BYTES 512
#define SHOWROOM_PHOTO_KEY_ON           "qa_lamp_on"
#define SHOWROOM_PHOTO_KEY_OFF          "qa_lamp_off"
#define SHOWROOM_PHOTO_KEY_STAND        "visitor_stand"
#define SHOWROOM_PHOTO_KEY_SIT          "visitor_sit"
#define SHOWROOM_PHOTO_KEY_MAX          24
#define SHOWROOM_PHOTO_SLOT_COUNT       2
#define SHOWROOM_PHOTO_RUN_ID_MAX       48

struct showroom_photo {
    char key[SHOWROOM_PHOTO_KEY_MAX];
    uint8_t *jpeg;
    size_t jpeg_len;
    int32_t w;
    int32_t h;
    bool has_lamp;
    int32_t lamp_x;
    int32_t lamp_y;
    bool has_roi;
    int32_t roi[4]; /* x1, y1, x2, y2 in photo pixels */
    bool has_focus;
    int32_t focus_x;
    uint32_t generation;
};

struct showroom_photos {
    char run_id[SHOWROOM_PHOTO_RUN_ID_MAX];
    uint32_t next_generation;
    struct showroom_photo slots[SHOWROOM_PHOTO_SLOT_COUNT];
};

/* Reassembly state for one chunked MQTT photo message. */
struct showroom_photo_rx {
    uint8_t *buf;
    size_t expected;
    size_t received;
    bool active;
};

/* Copy handed to the UI; the caller owns jpeg and frees it with copy_free. */
struct showroom_photo_copy {
    uint32_t generation;
    int32_t w;
    int32_t h;
    bool has_lamp;
    int32_t lamp_x;
    int32_t lamp_y;
    bool has_roi;
    int32_t roi[4];
    bool has_focus;
    int32_t focus_x;
    uint8_t *jpeg;
    size_t jpeg_len;
};

/* Focus-centered horizontal crop (full height) and scaled thumbnail size. */
struct showroom_photo_crop {
    int32_t src_x;
    int32_t src_w;
    int32_t dst_w;
    int32_t dst_h;
};

/*
 * Pure photo store (no locks, no UI). Photos are kept only for the current run
 * and keyed by step (qa_lamp_on / qa_lamp_off). Large buffers are allocated on
 * the heap (PSRAM on device) on demand.
 */
void showroom_photos_begin_run(struct showroom_photos *p, const char *run_id);
void showroom_photos_clear(struct showroom_photos *p);
bool showroom_photos_accept(
    struct showroom_photos *p, const uint8_t *data, size_t len);
const struct showroom_photo *showroom_photos_get(
    const struct showroom_photos *p, const char *key);

bool showroom_photo_rx_feed(
    struct showroom_photo_rx *rx,
    const uint8_t *data,
    size_t data_len,
    size_t offset,
    size_t total,
    const uint8_t **out_whole);
void showroom_photo_rx_free(struct showroom_photo_rx *rx);

/*
 * Process-wide store shared by the MQTT model (writer) and the UI (reader).
 * Thread-safe on device; the host/simulator build is single-threaded.
 */
void showroom_photo_store_init(void);
bool showroom_photo_store_begin_run(const char *run_id);
bool showroom_photo_store_clear(void);
/* Start pressed: drop the photos and never take that round's photos again. */
bool showroom_photo_store_leave_run(void);
bool showroom_photo_store_accept(const uint8_t *data, size_t len);
uint32_t showroom_photo_store_generation(const char *key);
bool showroom_photo_store_copy(
    const char *key, struct showroom_photo_copy *out);
void showroom_photo_copy_free(struct showroom_photo_copy *copy);
uint32_t showroom_photo_store_revision(void);
bool showroom_photo_store_has(const char *key);

/* Marks drawn into a decoded photo (RGB565 as the panel stores it). */
#define SHOWROOM_PHOTO_MARK_LAMP  0xFFE0 /* yellow ring around the white lamp */
#define SHOWROOM_PHOTO_MARK_ROI   0x07FF /* cyan box around the head range   */
#define SHOWROOM_PHOTO_MARK_EDGE  0x1084 /* dark outline under both         */

/*
 * Draw the lamp ring and the head box into a decoded photo, using the photo's
 * own pixel coordinates, so they line up at any display size.
 *
 * px holds w * h pixels of RGB565, one row after another (stride = w). The lamp
 * ring is hollow, so the lamp itself stays visible inside it. A lamp or roi
 * the photo does not have is not drawn. Every write stays inside the image.
 */
void showroom_photo_draw_marks(
    uint16_t *px, int w, int h, const struct showroom_photo_copy *photo);

bool showroom_photo_calc_crop(
    int32_t src_w,
    int32_t src_h,
    bool has_focus,
    int32_t focus_x,
    int32_t box_w,
    int32_t box_h,
    struct showroom_photo_crop *out);

void showroom_photo_scale_crop(
    const uint16_t *src,
    int32_t src_w,
    int32_t src_h,
    const struct showroom_photo_crop *crop,
    uint16_t *dst);

#ifdef __cplusplus
}
#endif

#endif /* SHOWROOM_PHOTO_H */
