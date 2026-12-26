#!/usr/bin/env python3
"""Judged photos on the panel: cases D5-D9 of docs/showroom-acceptance.md."""
import re
import unittest
from pathlib import Path

from host_test_helper import compile_and_run_c_test

ROOT = Path(__file__).resolve().parent.parent
SHOWROOM = ROOT / "main/showroom"

HARNESS = r"""
#include "showroom_photo.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t msg[SHOWROOM_PHOTO_MAX_BYTES + 64];

static size_t build(const char *run, const char *key, int claimed, int actual, uint8_t fill)
{
    int n = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"%s\",\"key\":\"%s\",\"check_id\":\"c\",\"taken_at\":\"t\","
        "\"w\":400,\"h\":225,\"len\":%d,\"lamp\":[172,45],\"roi\":[116,8,179,54]}\n", run, key, claimed);
    memset(msg + n, fill, (size_t)actual);
    if (actual >= 4) {
        msg[n] = 0xFF; msg[n + 1] = 0xD8;
        msg[n + actual - 2] = 0xFF; msg[n + actual - 1] = 0xD9;
    }
    return (size_t)(n + actual);
}

int main(void)
{
    struct showroom_photos *p = calloc(1, sizeof(*p));
    const struct showroom_photo *ph;
    assert(!showroom_photos_accept(p, msg, build("r1", "qa_lamp_on", 100, 100, 1))); /* no run yet */

    showroom_photos_begin_run(p, "r1");
    assert(showroom_photos_accept(p, msg, build("r1", "qa_lamp_on", 100, 100, 1)));
    ph = showroom_photos_get(p, "qa_lamp_on");
    assert(ph && ph->jpeg_len == 100 && ph->jpeg[0] == 0xFF && ph->jpeg[50] == 1);
    assert(ph->w == 400 && ph->h == 225);
    assert(ph->has_lamp && ph->lamp_x == 172 && ph->lamp_y == 45);
    assert(ph->has_roi && ph->roi[0] == 116 && ph->roi[3] == 54);
    assert(showroom_photos_get(p, "qa_lamp_off") == NULL);

    /* same run again: keep the photo; new run: drop it at once */
    showroom_photos_begin_run(p, "r1");
    assert(showroom_photos_get(p, "qa_lamp_on"));
    showroom_photos_begin_run(p, "r2");
    assert(showroom_photos_get(p, "qa_lamp_on") == NULL);
    assert(!showroom_photos_accept(p, msg, build("r1", "qa_lamp_on", 100, 100, 1))); /* late */
    assert(showroom_photos_get(p, "qa_lamp_on") == NULL);

    /* broken messages never replace a good photo */
    assert(showroom_photos_accept(p, msg, build("r2", "qa_lamp_off", 60, 60, 7)));
    assert(!showroom_photos_accept(p, msg, build("r2", "qa_lamp_off", 90, 60, 8)));
    assert(!showroom_photos_accept(p, msg, build("r2", "qa_lamp_off", 50, 60, 8)));
    assert(!showroom_photos_accept(p, msg, build("r2", "other", 60, 60, 8)));
    size_t n = build("r2", "qa_lamp_off", 60, 60, 8);
    msg[n - 60] = 0;                                   /* not a JPEG */
    assert(!showroom_photos_accept(p, msg, n));
    assert(!showroom_photos_accept(p, msg, 0));
    memset(msg, 'x', sizeof(msg));                     /* no header line */
    assert(!showroom_photos_accept(p, msg, 2000));
    assert(!showroom_photos_accept(p, msg, SHOWROOM_PHOTO_MAX_BYTES + 1));
    ph = showroom_photos_get(p, "qa_lamp_off");
    assert(ph && ph->jpeg_len == 60 && ph->jpeg[30] == 7);

    /* chunked MQTT delivery */
    struct showroom_photo_rx rx = {0};
    static uint8_t copy[sizeof(msg)];
    n = build("r2", "qa_lamp_on", 5000, 5000, 9);
    memcpy(copy, msg, n);
    const uint8_t *whole = NULL;
    assert(!showroom_photo_rx_feed(&rx, copy, 2000, 0, n, &whole));
    assert(!showroom_photo_rx_feed(&rx, copy + 2000, 2000, 2000, n, &whole));
    assert(showroom_photo_rx_feed(&rx, copy + 4000, n - 4000, 4000, n, &whole));
    assert(whole && showroom_photos_accept(p, whole, n));
    /* a missing piece spoils the message */
    assert(!showroom_photo_rx_feed(&rx, copy, 2000, 0, n, &whole));
    assert(!showroom_photo_rx_feed(&rx, copy + 4000, n - 4000, 4000, n, &whole));
    /* oversized messages are refused from the first piece */
    assert(!showroom_photo_rx_feed(&rx, copy, 2000, 0, SHOWROOM_PHOTO_MAX_BYTES + 1, &whole));
    /* out-of-order / mismatched total_len chunks fail cleanly */
    assert(!showroom_photo_rx_feed(&rx, copy, 2000, 0, n, &whole));
    assert(!showroom_photo_rx_feed(&rx, copy + 2000, 1000, 2000, n - 1, &whole));
    /* extra v1 float fields and exclusive-edge roi are accepted */
    int hn = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"r2\",\"key\":\"qa_lamp_on\",\"w\":400,\"h\":225,"
        "\"len\":40,\"score\":0.92,\"dt\":1.5e-2,\"lamp\":null,\"roi\":[0,0,400,225]}\n");
    memset(msg + hn, 0x33, 40);
    msg[hn] = 0xFF; msg[hn + 1] = 0xD8;
    msg[hn + 38] = 0xFF; msg[hn + 39] = 0xD9;
    assert(showroom_photos_accept(p, msg, (size_t)(hn + 40)));
    ph = showroom_photos_get(p, "qa_lamp_on");
    assert(ph && !ph->has_lamp && ph->has_roi && ph->roi[2] == 400 && ph->roi[3] == 225);

    /* store stress loop: 500 consecutive rounds with copy/free and replacements */
    showroom_photo_store_init();
    for (int round = 0; round < 500; round++) {
        char rid[48];
        snprintf(rid, sizeof(rid), "20261225-101500-%03d-light", round);
        assert(showroom_photo_store_begin_run(rid));
        assert(!showroom_photo_store_has("qa_lamp_on"));
        size_t mlen = build(rid, "qa_lamp_on", 2048, 2048, (uint8_t)(round & 0xFF));
        assert(showroom_photo_store_accept(msg, mlen));
        /* late photo from previous round is rejected */
        if (round > 0) {
            char prev[48];
            snprintf(prev, sizeof(prev), "20261225-101500-%03d-light", round - 1);
            assert(!showroom_photo_store_accept(msg, build(prev, "qa_lamp_off", 200, 200, 5)));
        }
        struct showroom_photo_copy c;
        assert(showroom_photo_store_copy("qa_lamp_on", &c));
        assert(c.jpeg != NULL && c.jpeg_len == 2048 && c.jpeg[100] == (uint8_t)(round & 0xFF));
        showroom_photo_copy_free(&c);
        /* same run again (e.g. $P/result after $P/photo) keeps the photo */
        assert(!showroom_photo_store_begin_run(rid));
        assert(showroom_photo_store_has("qa_lamp_on"));
    }
    /* Start pressed: a late heartbeat of the round just left must not re-arm it */
    assert(showroom_photo_store_begin_run("old-run"));
    assert(showroom_photo_store_accept(msg, build("old-run", "qa_lamp_on", 200, 200, 5)));
    assert(showroom_photo_store_leave_run());
    showroom_photo_store_leave_run();                  /* double tap */
    assert(!showroom_photo_store_begin_run("old-run"));
    assert(!showroom_photo_store_accept(msg, build("old-run", "qa_lamp_on", 200, 200, 5)));
    assert(!showroom_photo_store_has("qa_lamp_on"));
    assert(showroom_photo_store_begin_run("new-run"));
    assert(showroom_photo_store_accept(msg, build("new-run", "qa_lamp_on", 200, 200, 6)));
    assert(!showroom_photo_store_begin_run("old-run"));
    assert(showroom_photo_store_has("qa_lamp_on"));
    showroom_photo_store_clear();
    assert(!showroom_photo_store_has("qa_lamp_on"));

    /* motion keys (visitor_stand / visitor_sit) + focus parsing + F3 cross-mode isolation */
    showroom_photos_begin_run(p, "r-motion-1");
    hn = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"r-motion-1\",\"key\":\"visitor_stand\",\"w\":400,\"h\":225,"
        "\"len\":40,\"lamp\":null,\"roi\":null,\"focus\":220}\n");
    memset(msg + hn, 0x41, 40);
    msg[hn] = 0xFF; msg[hn + 1] = 0xD8; msg[hn + 38] = 0xFF; msg[hn + 39] = 0xD9;
    assert(showroom_photos_accept(p, msg, (size_t)(hn + 40)));
    ph = showroom_photos_get(p, "visitor_stand");
    assert(ph && !ph->has_lamp && !ph->has_roi && ph->has_focus && ph->focus_x == 220);
    /* slot 0 holds visitor_stand, so asking for qa_lamp_on must return NULL (F3) */
    assert(showroom_photos_get(p, "qa_lamp_on") == NULL);

    /* focus: null and focus omitted both leave has_focus == false */
    hn = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"r-motion-1\",\"key\":\"visitor_sit\",\"w\":400,\"h\":225,"
        "\"len\":40,\"lamp\":null,\"roi\":null,\"focus\":null}\n");
    memset(msg + hn, 0x42, 40);
    msg[hn] = 0xFF; msg[hn + 1] = 0xD8; msg[hn + 38] = 0xFF; msg[hn + 39] = 0xD9;
    assert(showroom_photos_accept(p, msg, (size_t)(hn + 40)));
    ph = showroom_photos_get(p, "visitor_sit");
    assert(ph && !ph->has_focus);
    assert(showroom_photos_get(p, "qa_lamp_off") == NULL);

    /* invalid focus type is rejected */
    hn = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"r-motion-1\",\"key\":\"visitor_sit\",\"w\":400,\"h\":225,"
        "\"len\":40,\"focus\":\"bad\"}\n");
    memset(msg + hn, 0x43, 40);
    msg[hn] = 0xFF; msg[hn + 1] = 0xD8; msg[hn + 38] = 0xFF; msg[hn + 39] = 0xD9;
    assert(!showroom_photos_accept(p, msg, (size_t)(hn + 40)));

    /* out-of-bounds focus integer is accepted and clamped at crop time */
    hn = snprintf((char *)msg, sizeof(msg),
        "{\"v\":1,\"run_id\":\"r-motion-1\",\"key\":\"visitor_sit\",\"w\":400,\"h\":225,"
        "\"len\":40,\"focus\":999}\n");
    memset(msg + hn, 0x44, 40);
    msg[hn] = 0xFF; msg[hn + 1] = 0xD8; msg[hn + 38] = 0xFF; msg[hn + 39] = 0xD9;
    assert(showroom_photos_accept(p, msg, (size_t)(hn + 40)));
    ph = showroom_photos_get(p, "visitor_sit");
    assert(ph && ph->has_focus && ph->focus_x == 999);

    /* F5 focus-centered crop calculation: center, edges, out-of-bounds, null/omitted, wide box */
    struct showroom_photo_crop cr;
    assert(showroom_photo_calc_crop(400, 225, true, 200, 224, 200, &cr));
    assert(cr.src_w == 252 && cr.src_x == 74 && cr.dst_w == 224 && cr.dst_h == 200);
    /* omitted / null -> center (200) */
    assert(showroom_photo_calc_crop(400, 225, false, 0, 224, 200, &cr));
    assert(cr.src_w == 252 && cr.src_x == 74 && cr.dst_w == 224 && cr.dst_h == 200);
    /* left edge & left out-of-bounds clamp to 0 */
    assert(showroom_photo_calc_crop(400, 225, true, 0, 224, 200, &cr));
    assert(cr.src_x == 0 && cr.src_w == 252);
    assert(showroom_photo_calc_crop(400, 225, true, -120, 224, 200, &cr));
    assert(cr.src_x == 0 && cr.src_w == 252);
    /* right edge & right out-of-bounds clamp to src_w - src_w_used */
    assert(showroom_photo_calc_crop(400, 225, true, 399, 224, 200, &cr));
    assert(cr.src_x == 148 && cr.src_w == 252 && cr.src_x + cr.src_w == 400);
    assert(showroom_photo_calc_crop(400, 225, true, 999, 224, 200, &cr));
    assert(cr.src_x == 148 && cr.src_w == 252 && cr.src_x + cr.src_w == 400);
    /* box wider than 16:9: full source width, aspect-preserving dst_w <= box_w */
    assert(showroom_photo_calc_crop(400, 225, true, 120, 224, 120, &cr));
    assert(cr.src_x == 0 && cr.src_w == 400 && cr.dst_w == 213 && cr.dst_h == 120);
    /* invalid inputs rejected */
    assert(!showroom_photo_calc_crop(0, 225, false, 0, 224, 200, &cr));
    assert(!showroom_photo_calc_crop(400, 225, false, 0, 224, 0, &cr));
    assert(!showroom_photo_calc_crop(400, 225, false, 0, 224, 200, NULL));

    /* scale_crop copies the focused region accurately */
    static uint16_t src_px[400 * 225];
    static uint16_t dst_px[224 * 200];
    for (int y = 0; y < 225; y++) {
        for (int x = 0; x < 400; x++) {
            src_px[y * 400 + x] = (x >= 250) ? 0xF800 : 0x001F; /* left blue, right red */
        }
    }
    assert(showroom_photo_calc_crop(400, 225, true, 350, 224, 200, &cr));
    showroom_photo_scale_crop(src_px, 400, 225, &cr, dst_px);
    /* crop is [148..400), so x=250 is at ~40% of dst_w: left side blue, right side red */
    assert(dst_px[100 * 224 + 10] == 0x001F);
    assert(dst_px[100 * 224 + 210] == 0xF800);

    showroom_photo_rx_free(&rx);
    showroom_photos_clear(p);
    free(p);
    puts("showroom_photo: ALL PASSED");
    return 0;
}
"""


JPEG_HARNESS = r"""
#include "showroom_photo_jpeg.h"
#include "sim_test_photos.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint16_t frame[400 * 225];
static uint8_t work[SHOWROOM_PHOTO_JPEG_WORK_BYTES];

int main(void)
{
    assert(showroom_photo_jpeg_decode(
        sim_photo_lamp_on, sim_photo_lamp_on_len, 400, 225, frame, work, sizeof(work)));
    /* Orange duck beak around (104, 67): R must be much brighter than B (no BGR swap). */
    uint16_t beak = frame[67 * 400 + 104];
    int r5 = (beak >> 11) & 0x1F;
    int g6 = (beak >> 5) & 0x3F;
    int b5 = beak & 0x1F;
    assert(r5 >= 24 && g6 >= 32 && b5 <= 12);

    /* Wrong expected dimensions and broken data are rejected. */
    assert(!showroom_photo_jpeg_decode(
        sim_photo_lamp_on, sim_photo_lamp_on_len, 320, 225, frame, work, sizeof(work)));
    uint8_t junk[32] = {0xFF, 0xD8, 0x00, 0x01};
    assert(!showroom_photo_jpeg_decode(junk, sizeof(junk), 400, 225, frame, work, sizeof(work)));

    puts("showroom_photo_jpeg: ALL PASSED");
    return 0;
}
"""


MARK_HARNESS = r"""
#include "showroom_photo.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 400
#define H 225
#define BG 0x8410

static uint16_t img[W * H];
static uint16_t keep[W * H];

/* How many pixels differ from two images. */
static int diff_count(const uint16_t *a, const uint16_t *b)
{
    int n = 0;
    for (int i = 0; i < W * H; i++) {
        n += a[i] != b[i];
    }
    return n;
}

static struct showroom_photo_copy photo(
    int lamp_x, int lamp_y, const int *roi)
{
    struct showroom_photo_copy c;
    memset(&c, 0, sizeof(c));
    if (lamp_x >= 0) {
        c.has_lamp = true;
        c.lamp_x = lamp_x;
        c.lamp_y = lamp_y;
    }
    if (roi != NULL) {
        c.has_roi = true;
        memcpy(c.roi, roi, sizeof(c.roi));
    }
    return c;
}

static uint16_t at(int x, int y) { return img[y * W + x]; }
static void fill(void) { for (int i = 0; i < W * H; i++) img[i] = BG; }

int main(void)
{
    const int roi[4] = {116, 8, 179, 54};
    struct showroom_photo_copy p = photo(172, 45, roi);

    /* The lamp ring lies on the circle around the reported lamp point. */
    fill();
    showroom_photo_draw_marks(img, W, H, &p);
    assert(at(172, 45) == BG);            /* the lamp itself stays visible */
    assert(at(172 + 14, 45) != BG);       /* on the ring */
    assert(at(172, 45 + 14) != BG);
    assert(at(172 - 14, 45) != BG);
    assert(at(172 - 4, 45) == BG);        /* well inside the ring */
    assert(at(172 - 20, 45) == BG);       /* well outside it */
    /* Head box: outline only, top edge and left edge, inside left empty. */
    assert(at(117, 9) != BG && at(117, 10) != BG);
    assert(at(116, 53) != BG && at(179, 53) != BG && at(179, 9) != BG);
    assert(at(140, 30) == BG);

    /* No annotations: nothing is drawn. */
    struct showroom_photo_copy none = photo(-1, -1, NULL);
    fill();
    memcpy(keep, img, sizeof(img));
    showroom_photo_draw_marks(img, W, H, &none);
    assert(diff_count(img, keep) == 0);
    /* Lamp only. */
    struct showroom_photo_copy only_lamp = photo(172, 45, NULL);
    fill();
    showroom_photo_draw_marks(img, W, H, &only_lamp);
    assert(at(172 + 14, 45) != BG && at(117, 9) == BG);
    /* ROI only. */
    struct showroom_photo_copy only_roi = photo(-1, -1, roi);
    fill();
    showroom_photo_draw_marks(img, W, H, &only_roi);
    assert(at(172 + 14, 45) == BG && at(117, 9) != BG);

    /* Drawing twice on the same pixels changes nothing the second time. */
    uint16_t twice[W * H];
    memcpy(twice, img, sizeof(img));
    showroom_photo_draw_marks(img, W, H, &only_roi);
    assert(diff_count(img, twice) == 0);

    /* Coordinates on the edge and far outside stay inside the image. */
    const int big_roi[4] = {-500, -500, 900, 900};
    struct showroom_photo_copy edge = photo(0, 0, big_roi);
    fill();
    showroom_photo_draw_marks(img, W, H, &edge);
    assert(at(0, 0) != BG && at(W - 1, H - 1) != BG);
    /* Guard pixels catch an out-of-bounds write next to the image. */
    struct showroom_photo_copy corner = photo(W - 1, H - 1, NULL);
    fill();
    showroom_photo_draw_marks(img, W, H, &corner);
    assert(at(W - 1, H - 1) == BG && at(W - 1 - 14, H - 1) != BG);

    /* NULL pointers and empty images are ignored. */
    showroom_photo_draw_marks(NULL, W, H, &p);
    showroom_photo_draw_marks(img, 0, H, &p);
    showroom_photo_draw_marks(img, W, 0, &p);
    showroom_photo_draw_marks(img, W, H, NULL);

    puts("showroom_photo marks: ALL PASSED");
    return 0;
}
"""


class PhotoMarkTest(unittest.TestCase):
    def test_mark_pixels_land_where_expected(self):
        proc = compile_and_run_c_test(
            MARK_HARNESS, sources=[SHOWROOM / "showroom_photo.c"],
            include_dirs=[SHOWROOM], ldflags=["-lm"], binary_name="test_showroom_photo_marks")
        self.assertEqual(proc.returncode, 0)


ANNOUNCE_HARNESS = r"""
#include "showroom_store.h"
#include "view_data_types.h"
#include "view_event.h"
#include <assert.h>
#include <stdlib.h>

static int calls;
static uint32_t last_revision;
static view_event_delivery_t answer;

view_event_delivery_t view_event_publish_state(
    enum view_event_id id, const void *payload, size_t size)
{
    assert(id == VIEW_EVENT_SHOWROOM_STATE && size == sizeof(struct view_data_showroom_state));
    last_revision = ((const struct view_data_showroom_state *)payload)->revision;
    calls++;
    return answer;
}

int main(void)
{
    struct showroom_snapshot *snap = calloc(1, sizeof(*snap));
    answer = VIEW_EVENT_DELIVERY_ENQUEUED;
    showroom_store_publish(snap);
    showroom_store_retry_announce();
    assert(calls == 1);                       /* delivered: nothing to repeat */
    answer = VIEW_EVENT_DELIVERY_DROPPED;
    uint32_t rev = showroom_store_publish(snap);
    showroom_store_retry_announce();
    assert(calls == 3 && last_revision == rev); /* dropped again: stays pending */
    answer = VIEW_EVENT_DELIVERY_COALESCED;
    showroom_store_retry_announce();
    showroom_store_retry_announce();
    assert(calls == 4 && last_revision == rev);
    free(snap);
    return 0;
}
"""


class PhotoTest(unittest.TestCase):
    def test_dropped_refresh_event_is_sent_again(self):
        proc = compile_and_run_c_test(
            ANNOUNCE_HARNESS,
            sources=[SHOWROOM / "showroom_store.c", SHOWROOM / "showroom_protocol.c"],
            include_dirs=[SHOWROOM, ROOT / "main", ROOT / "main/view_event"],
            ldflags=["-lm"], binary_name="test_showroom_announce")
        self.assertEqual(proc.returncode, 0)

    def test_d5_to_d8_photo_store(self):
        proc = compile_and_run_c_test(
            HARNESS, sources=[SHOWROOM / "showroom_photo.c", SHOWROOM / "showroom_protocol.c"],
            include_dirs=[SHOWROOM], ldflags=["-lm"], binary_name="test_showroom_photo")
        self.assertEqual(proc.returncode, 0)

    def test_d7_missing_photo_is_said_plainly(self):
        self.assertIn("I18N_SR_PHOTO_MISSING", (ROOT / "main/pages/page_showroom.c").read_text(encoding="utf-8"))
        i18n_def = (ROOT / "main/i18n/i18n_strings.def").read_text(encoding="utf-8")
        self.assertIn("照片未收到", i18n_def)
        self.assertIn("Photo missing", i18n_def)

    def test_d9_home_page_shows_no_old_result(self):
        page = (ROOT / "main/pages/page_showroom.c").read_text(encoding="utf-8")
        i18n_def = (ROOT / "main/i18n/i18n_strings.def").read_text(encoding="utf-8")
        self.assertIsNone(re.search(r'"上次', page + i18n_def))

    def test_jpeg_decode_preserves_rgb_channel_order(self):
        tjpgd = ROOT / "managed_components/lvgl__lvgl/src/libs/tjpgd/tjpgd.c"
        if not tjpgd.is_file():
            self.skipTest("managed_components/lvgl__lvgl not present")
        proc = compile_and_run_c_test(
            JPEG_HARNESS,
            sources=[
                SHOWROOM / "showroom_photo_jpeg.c",
                ROOT / "sim/assets/sim_test_photos.c",
                tjpgd,
            ],
            include_dirs=[
                SHOWROOM,
                ROOT / "sim/assets",
                ROOT / "managed_components/lvgl__lvgl/src",
            ],
            stub_headers={"lv_conf.h": "#define LV_USE_TJPGD 1\n"},
            defines=["LV_CONF_INCLUDE_SIMPLE=1"],
            extra_cflags=["-Wno-unused-parameter", "-Wno-sign-compare"],
            binary_name="test_showroom_photo_jpeg",
        )
        self.assertEqual(proc.returncode, 0)


if __name__ == "__main__":
    unittest.main()
