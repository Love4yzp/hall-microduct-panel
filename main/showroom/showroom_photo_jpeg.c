#include "showroom_photo_jpeg.h"

#include <string.h>

/* LVGL's bundled TJpgDec. Firmware exposes it through LVGL's public include
 * path; the simulator's CMake adds the same directory for this file only. */
#include "libs/tjpgd/tjpgd.h"

typedef struct {
    const uint8_t *jpeg;
    size_t len;
    size_t pos;
    uint16_t *rgb565;
    int32_t stride_px;
} photo_decode_t;

static size_t photo_input(JDEC *jd, uint8_t *buff, size_t nbyte)
{
    photo_decode_t *src = (photo_decode_t *)jd->device;
    size_t remaining = src->len - src->pos;
    if (nbyte > remaining) {
        nbyte = remaining;
    }
    if (buff != NULL && nbyte > 0) {
        memcpy(buff, src->jpeg + src->pos, nbyte);
    }
    src->pos += nbyte;
    return nbyte;
}

/* LVGL's bundled TJpgDec outputs BGR888 (B, G, R — see tjpgd.c jd_mcu_output)
 * one MCU (up to 16x16 px) at a time. */
static int photo_output(JDEC *jd, void *bitmap, JRECT *rect)
{
    photo_decode_t *out = (photo_decode_t *)jd->device;
    const uint8_t *src = (const uint8_t *)bitmap;
    for (int y = rect->top; y <= rect->bottom; y++) {
        uint16_t *dst = out->rgb565 + (size_t)y * out->stride_px + rect->left;
        for (int x = rect->left; x <= rect->right; x++) {
            uint8_t b = src[0], g = src[1], r = src[2];
            src += 3;
            *dst++ = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }
    return 1; /* keep going */
}

bool showroom_photo_jpeg_decode(
    const uint8_t *jpeg,
    size_t jpeg_len,
    int32_t w,
    int32_t h,
    uint16_t *out_rgb565,
    void *work,
    size_t work_len)
{
    if (jpeg == NULL || out_rgb565 == NULL || work == NULL ||
        w <= 0 || h <= 0 || (int64_t)w * h > SHOWROOM_PHOTO_MAX_PIXELS ||
        work_len < SHOWROOM_PHOTO_JPEG_WORK_BYTES) {
        return false;
    }

    photo_decode_t dec = {
        .jpeg = jpeg,
        .len = jpeg_len,
        .pos = 0,
        .rgb565 = out_rgb565,
        .stride_px = w,
    };
    JDEC jd;
    if (jd_prepare(&jd, photo_input, work, work_len, &dec) != JDR_OK) {
        return false;
    }
    /* The header told us the size; a JPEG of another size is not our photo. */
    if (jd.width != (uint16_t)w || jd.height != (uint16_t)h || jd.ncomp != 3) {
        return false;
    }
    return jd_decomp(&jd, photo_output, 0) == JDR_OK;
}
