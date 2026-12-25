#ifndef SHOWROOM_PHOTO_JPEG_H
#define SHOWROOM_PHOTO_JPEG_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Baseline JPEG -> RGB565 for the judged photos.
 *
 * Uses LVGL's bundled TJpgDec, so the panel and the simulator decode with the
 * same code. The decoder needs a scratch pool of SHOWROOM_PHOTO_JPEG_WORK_BYTES;
 * allocate it from the LVGL heap so it lands in PSRAM on the panel.
 */
#define SHOWROOM_PHOTO_JPEG_WORK_BYTES 4096
#define SHOWROOM_PHOTO_MAX_PIXELS     (1024 * 1024)

/*
 * Decode `jpeg` into `out_rgb565`. Returns false for a broken or unsupported
 * (e.g. progressive) JPEG; nothing is written in that case.
 *
 * The frame size is w * h * 2 bytes.
 */
bool showroom_photo_jpeg_decode(
    const uint8_t *jpeg,
    size_t jpeg_len,
    int32_t w,
    int32_t h,
    uint16_t *out_rgb565,
    void *work,
    size_t work_len);

#ifdef __cplusplus
}
#endif

#endif /* SHOWROOM_PHOTO_JPEG_H */
