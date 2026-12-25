#include "showroom_photo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif

/* ── Allocation helpers (strict PSRAM on device, plain heap on host) ─────── */

static void *photo_alloc(size_t size)
{
#ifdef ESP_PLATFORM
    /* Photos are optional and up to 40 KiB each; never steal internal DRAM
     * from Wi-Fi / MQTT / FreeRTOS task stacks. */
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(size);
#endif
}

static void photo_free(void *ptr)
{
    if (ptr == NULL) {
        return;
    }
#ifdef ESP_PLATFORM
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}

static int photo_key_slot(const char *key)
{
    if (key == NULL) {
        return -1;
    }
    if (strcmp(key, SHOWROOM_PHOTO_KEY_ON) == 0 ||
        strcmp(key, SHOWROOM_PHOTO_KEY_STAND) == 0) {
        return 0;
    }
    if (strcmp(key, SHOWROOM_PHOTO_KEY_OFF) == 0 ||
        strcmp(key, SHOWROOM_PHOTO_KEY_SIT) == 0) {
        return 1;
    }
    return -1;
}

static bool photo_slot_matches(
    const struct showroom_photo *slot, const char *key)
{
    return slot->jpeg != NULL && key != NULL && strcmp(slot->key, key) == 0;
}

static void photo_release(struct showroom_photo *slot)
{
    photo_free(slot->jpeg);
    uint32_t gen = slot->generation;
    memset(slot, 0, sizeof(*slot));
    slot->generation = gen;
}

/* ── Minimal header JSON scanner ─────────────────────────────────────────── */

struct header_scan {
    const char *s;
    size_t len;
    size_t pos;
};

static void scan_ws(struct header_scan *c)
{
    while (c->pos < c->len) {
        char ch = c->s[c->pos];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
            break;
        }
        c->pos++;
    }
}

static bool scan_ch(struct header_scan *c, char expected)
{
    scan_ws(c);
    if (c->pos < c->len && c->s[c->pos] == expected) {
        c->pos++;
        return true;
    }
    return false;
}

static bool scan_literal(struct header_scan *c, const char *lit)
{
    scan_ws(c);
    size_t n = strlen(lit);
    if (c->pos + n > c->len || memcmp(c->s + c->pos, lit, n) != 0) {
        return false;
    }
    c->pos += n;
    return true;
}

static bool is_hex(char h)
{
    return (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') ||
           (h >= 'A' && h <= 'F');
}

static bool scan_string(struct header_scan *c, char *out, size_t cap)
{
    if (!scan_ch(c, '"')) {
        return false;
    }
    size_t used = 0;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    while (c->pos < c->len) {
        unsigned char ch = (unsigned char)c->s[c->pos++];
        if (ch == '"') {
            return true;
        }
        if (ch < 0x20U) {
            return false;
        }
        char decoded = (char)ch;
        if (ch == '\\') {
            if (c->pos >= c->len) {
                return false;
            }
            char esc = c->s[c->pos++];
            switch (esc) {
                case '"': case '\\': case '/': decoded = esc; break;
                case 'b': decoded = '\b'; break;
                case 'f': decoded = '\f'; break;
                case 'n': decoded = '\n'; break;
                case 'r': decoded = '\r'; break;
                case 't': decoded = '\t'; break;
                case 'u':
                    if (c->pos + 4 > c->len) {
                        return false;
                    }
                    for (size_t i = 0; i < 4; i++) {
                        if (!is_hex(c->s[c->pos + i])) {
                            return false;
                        }
                    }
                    c->pos += 4;
                    decoded = '?';
                    break;
                default:
                    return false;
            }
        }
        if (out != NULL && used + 1 < cap) {
            out[used++] = decoded;
            out[used] = '\0';
        }
    }
    return false;
}

static bool scan_int(struct header_scan *c, int32_t *out)
{
    scan_ws(c);
    size_t start = c->pos;
    bool neg = (c->pos < c->len && c->s[c->pos] == '-');
    if (neg) {
        c->pos++;
    }
    if (c->pos >= c->len || c->s[c->pos] < '0' || c->s[c->pos] > '9') {
        c->pos = start;
        return false;
    }
    int64_t value = 0;
    while (c->pos < c->len && c->s[c->pos] >= '0' && c->s[c->pos] <= '9') {
        value = value * 10 + (c->s[c->pos++] - '0');
        if (value > 2147483647LL) {
            return false;
        }
    }
    *out = (int32_t)(neg ? -value : value);
    return true;
}

static bool scan_skip_number(struct header_scan *c)
{
    scan_ws(c);
    if (c->pos < c->len && c->s[c->pos] == '-') {
        c->pos++;
    }
    if (c->pos >= c->len || c->s[c->pos] < '0' || c->s[c->pos] > '9') {
        return false;
    }
    while (c->pos < c->len && c->s[c->pos] >= '0' && c->s[c->pos] <= '9') {
        c->pos++;
    }
    if (c->pos < c->len && c->s[c->pos] == '.') {
        c->pos++;
        if (c->pos >= c->len || c->s[c->pos] < '0' || c->s[c->pos] > '9') {
            return false;
        }
        while (c->pos < c->len && c->s[c->pos] >= '0' && c->s[c->pos] <= '9') {
            c->pos++;
        }
    }
    if (c->pos < c->len && (c->s[c->pos] == 'e' || c->s[c->pos] == 'E')) {
        c->pos++;
        if (c->pos < c->len && (c->s[c->pos] == '+' || c->s[c->pos] == '-')) {
            c->pos++;
        }
        if (c->pos >= c->len || c->s[c->pos] < '0' || c->s[c->pos] > '9') {
            return false;
        }
        while (c->pos < c->len && c->s[c->pos] >= '0' && c->s[c->pos] <= '9') {
            c->pos++;
        }
    }
    return true;
}

static bool scan_skip_value(struct header_scan *c, int depth)
{
    if (depth > 6) {
        return false;
    }
    scan_ws(c);
    if (c->pos >= c->len) {
        return false;
    }
    char ch = c->s[c->pos];
    if (ch == '"') {
        return scan_string(c, NULL, 0);
    }
    if (ch == '{') {
        c->pos++;
        if (scan_ch(c, '}')) {
            return true;
        }
        do {
            if (!scan_string(c, NULL, 0) || !scan_ch(c, ':') ||
                !scan_skip_value(c, depth + 1)) {
                return false;
            }
        } while (scan_ch(c, ','));
        return scan_ch(c, '}');
    }
    if (ch == '[') {
        c->pos++;
        if (scan_ch(c, ']')) {
            return true;
        }
        do {
            if (!scan_skip_value(c, depth + 1)) {
                return false;
            }
        } while (scan_ch(c, ','));
        return scan_ch(c, ']');
    }
    if (scan_literal(c, "true") || scan_literal(c, "false") ||
        scan_literal(c, "null")) {
        return true;
    }
    return scan_skip_number(c);
}

static bool scan_int_array(
    struct header_scan *c, int32_t *out, int count, bool *present)
{
    if (scan_literal(c, "null")) {
        *present = false;
        return true;
    }
    if (!scan_ch(c, '[')) {
        return false;
    }
    for (int i = 0; i < count; i++) {
        if (!scan_int(c, &out[i]) || (i + 1 < count && !scan_ch(c, ','))) {
            return false;
        }
    }
    if (!scan_ch(c, ']')) {
        return false;
    }
    *present = true;
    return true;
}

struct parsed_photo_header {
    int32_t version;
    char run_id[SHOWROOM_PHOTO_RUN_ID_MAX];
    char key[SHOWROOM_PHOTO_KEY_MAX];
    int32_t w;
    int32_t h;
    int32_t len;
    bool has_lamp;
    int32_t lamp[2];
    bool has_roi;
    int32_t roi[4];
    bool has_focus;
    int32_t focus_x;
};

static bool parse_header(
    const char *json, size_t len, struct parsed_photo_header *out)
{
    memset(out, 0, sizeof(*out));
    struct header_scan c = { .s = json, .len = len, .pos = 0 };
    if (!scan_ch(&c, '{')) {
        return false;
    }
    unsigned seen = 0;
    if (!scan_ch(&c, '}')) {
        do {
            char key[24];
            if (!scan_string(&c, key, sizeof(key)) || !scan_ch(&c, ':')) {
                return false;
            }
            bool ok;
            if (strcmp(key, "v") == 0) {
                ok = scan_int(&c, &out->version);
                seen |= 1U << 0;
            } else if (strcmp(key, "run_id") == 0) {
                ok = scan_string(&c, out->run_id, sizeof(out->run_id));
                seen |= 1U << 1;
            } else if (strcmp(key, "key") == 0) {
                ok = scan_string(&c, out->key, sizeof(out->key));
                seen |= 1U << 2;
            } else if (strcmp(key, "w") == 0) {
                ok = scan_int(&c, &out->w);
                seen |= 1U << 3;
            } else if (strcmp(key, "h") == 0) {
                ok = scan_int(&c, &out->h);
                seen |= 1U << 4;
            } else if (strcmp(key, "len") == 0) {
                ok = scan_int(&c, &out->len);
                seen |= 1U << 5;
            } else if (strcmp(key, "lamp") == 0) {
                ok = scan_int_array(&c, out->lamp, 2, &out->has_lamp);
            } else if (strcmp(key, "roi") == 0) {
                ok = scan_int_array(&c, out->roi, 4, &out->has_roi);
            } else if (strcmp(key, "focus") == 0) {
                if (scan_literal(&c, "null")) {
                    out->has_focus = false;
                    ok = true;
                } else {
                    ok = scan_int(&c, &out->focus_x);
                    out->has_focus = ok;
                }
            } else {
                ok = scan_skip_value(&c, 0);
            }
            if (!ok) {
                return false;
            }
        } while (scan_ch(&c, ','));
        if (!scan_ch(&c, '}')) {
            return false;
        }
    }
    scan_ws(&c);
    return c.pos == c.len && seen == 0x3FU &&
           out->version == 1 && out->run_id[0] != '\0' && out->key[0] != '\0';
}

/* ── Low-level photo store ───────────────────────────────────────────────── */

static void drop_all_slots(struct showroom_photos *p)
{
    for (int i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        photo_release(&p->slots[i]);
        p->slots[i].generation = ++p->next_generation;
    }
}

void showroom_photos_clear(struct showroom_photos *p)
{
    if (p == NULL) {
        return;
    }
    drop_all_slots(p);
    p->run_id[0] = '\0';
}

void showroom_photos_begin_run(struct showroom_photos *p, const char *run_id)
{
    if (p == NULL) {
        return;
    }
    char next[SHOWROOM_PHOTO_RUN_ID_MAX];
    snprintf(next, sizeof(next), "%s", run_id != NULL ? run_id : "");
    if (strcmp(p->run_id, next) == 0) {
        return;
    }
    drop_all_slots(p);
    memcpy(p->run_id, next, sizeof(p->run_id));
}

bool showroom_photos_accept(
    struct showroom_photos *p, const uint8_t *data, size_t len)
{
    if (p == NULL || data == NULL || len == 0 ||
        len > SHOWROOM_PHOTO_MAX_BYTES) {
        return false;
    }

    size_t scan_limit = len < (size_t)SHOWROOM_PHOTO_HEADER_MAX_BYTES + 1U
        ? len : (size_t)SHOWROOM_PHOTO_HEADER_MAX_BYTES + 1U;
    const uint8_t *nl_ptr = memchr(data, '\n', scan_limit);
    if (nl_ptr == NULL) {
        return false;
    }
    size_t nl = (size_t)(nl_ptr - data);
    if (nl == 0 || nl > (size_t)SHOWROOM_PHOTO_HEADER_MAX_BYTES) {
        return false;
    }

    struct parsed_photo_header hdr;
    if (!parse_header((const char *)data, nl, &hdr)) {
        return false;
    }
    if (p->run_id[0] == '\0' || strcmp(hdr.run_id, p->run_id) != 0) {
        return false;
    }
    int slot_idx = photo_key_slot(hdr.key);
    if (slot_idx < 0) {
        return false;
    }
    size_t jpeg_len = len - nl - 1U;
    if (jpeg_len < 4 || jpeg_len > SHOWROOM_PHOTO_MAX_BYTES ||
        hdr.len < 0 || (size_t)hdr.len != jpeg_len) {
        return false;
    }
    if (hdr.w <= 0 || hdr.h <= 0 || hdr.w > 1024 || hdr.h > 1024) {
        return false;
    }
    const uint8_t *jpeg = data + nl + 1U;
    if (jpeg[0] != 0xFF || jpeg[1] != 0xD8 ||
        jpeg[jpeg_len - 2] != 0xFF || jpeg[jpeg_len - 1] != 0xD9) {
        return false;
    }
    if (hdr.has_lamp &&
        (hdr.lamp[0] < 0 || hdr.lamp[0] >= hdr.w ||
         hdr.lamp[1] < 0 || hdr.lamp[1] >= hdr.h)) {
        return false;
    }
    if (hdr.has_roi &&
        (hdr.roi[0] < 0 || hdr.roi[1] < 0 ||
         hdr.roi[2] < hdr.roi[0] || hdr.roi[3] < hdr.roi[1] ||
         hdr.roi[2] > hdr.w || hdr.roi[3] > hdr.h)) {
        return false;
    }

    uint8_t *copy = photo_alloc(jpeg_len);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, jpeg, jpeg_len);

    struct showroom_photo *slot = &p->slots[slot_idx];
    photo_release(slot);
    snprintf(slot->key, sizeof(slot->key), "%s", hdr.key);
    slot->jpeg = copy;
    slot->jpeg_len = jpeg_len;
    slot->w = hdr.w;
    slot->h = hdr.h;
    slot->has_lamp = hdr.has_lamp;
    slot->lamp_x = hdr.lamp[0];
    slot->lamp_y = hdr.lamp[1];
    slot->has_roi = hdr.has_roi;
    memcpy(slot->roi, hdr.roi, sizeof(slot->roi));
    slot->has_focus = hdr.has_focus;
    slot->focus_x = hdr.focus_x;
    slot->generation = ++p->next_generation;
    return true;
}

const struct showroom_photo *showroom_photos_get(
    const struct showroom_photos *p, const char *key)
{
    int idx = (p != NULL) ? photo_key_slot(key) : -1;
    if (idx < 0) {
        return NULL;
    }
    const struct showroom_photo *slot = &p->slots[idx];
    return photo_slot_matches(slot, key) ? slot : NULL;
}

void showroom_photo_rx_free(struct showroom_photo_rx *rx)
{
    if (rx == NULL) {
        return;
    }
    photo_free(rx->buf);
    memset(rx, 0, sizeof(*rx));
}

bool showroom_photo_rx_feed(
    struct showroom_photo_rx *rx,
    const uint8_t *data,
    size_t data_len,
    size_t offset,
    size_t total,
    const uint8_t **out_whole)
{
    if (out_whole != NULL) {
        *out_whole = NULL;
    }
    if (rx == NULL || data == NULL || data_len == 0 || total == 0 ||
        total > SHOWROOM_PHOTO_MAX_BYTES || offset > total ||
        data_len > total - offset) {
        showroom_photo_rx_free(rx);
        return false;
    }

    if (offset == 0) {
        showroom_photo_rx_free(rx);
        rx->buf = photo_alloc(total);
        if (rx->buf == NULL) {
            return false;
        }
        rx->expected = total;
        rx->active = true;
    } else if (!rx->active || total != rx->expected || offset != rx->received) {
        showroom_photo_rx_free(rx);
        return false;
    }

    memcpy(rx->buf + offset, data, data_len);
    rx->received += data_len;
    if (rx->received == rx->expected) {
        rx->active = false;
        if (out_whole != NULL) {
            *out_whole = rx->buf;
        }
        return true;
    }
    return false;
}

/* ── Process-wide store (thread-safe on device) ──────────────────────────── */

static struct showroom_photos s_store;
/* The round the visitor left by pressing Start; its late messages must not
 * bring its photos back. */
static char s_left_run_id[SHOWROOM_PHOTO_RUN_ID_MAX];
static uint32_t s_store_revision = 0;
static bool s_store_initialized = false;
#ifdef ESP_PLATFORM
static SemaphoreHandle_t s_store_lock = NULL;
#endif

void showroom_photo_store_init(void)
{
    if (s_store_initialized) {
        return;
    }
#ifdef ESP_PLATFORM
    s_store_lock = xSemaphoreCreateMutex();
#endif
    memset(&s_store, 0, sizeof(s_store));
    s_store_revision = 0;
    s_store_initialized = true;
}

static void store_lock(void)
{
    if (!s_store_initialized) {
        showroom_photo_store_init();
    }
#ifdef ESP_PLATFORM
    if (s_store_lock != NULL) {
        xSemaphoreTake(s_store_lock, portMAX_DELAY);
    }
#endif
}

static void store_unlock(void)
{
#ifdef ESP_PLATFORM
    if (s_store_lock != NULL) {
        xSemaphoreGive(s_store_lock);
    }
#endif
}

bool showroom_photo_store_begin_run(const char *run_id)
{
    store_lock();
    if (run_id != NULL && run_id[0] != '\0' &&
        strncmp(run_id, s_left_run_id, sizeof(s_left_run_id) - 1) == 0) {
        store_unlock();
        return false;
    }
    char before[SHOWROOM_PHOTO_RUN_ID_MAX];
    memcpy(before, s_store.run_id, sizeof(before));
    showroom_photos_begin_run(&s_store, run_id);
    bool changed = strcmp(before, s_store.run_id) != 0;
    if (changed) {
        s_store_revision++;
    }
    store_unlock();
    return changed;
}

bool showroom_photo_store_clear(void)
{
    store_lock();
    bool had = s_store.run_id[0] != '\0';
    for (int i = 0; i < SHOWROOM_PHOTO_SLOT_COUNT; i++) {
        had = had || s_store.slots[i].jpeg != NULL;
    }
    showroom_photos_clear(&s_store);
    if (had) {
        s_store_revision++;
    }
    store_unlock();
    return had;
}

bool showroom_photo_store_leave_run(void)
{
    store_lock();
    if (s_store.run_id[0] != '\0') {
        memcpy(s_left_run_id, s_store.run_id, sizeof(s_left_run_id));
    }
    store_unlock();
    return showroom_photo_store_clear();
}

bool showroom_photo_store_accept(const uint8_t *data, size_t len)
{
    store_lock();
    bool ok = showroom_photos_accept(&s_store, data, len);
    if (ok) {
        s_store_revision++;
    }
    store_unlock();
    return ok;
}

uint32_t showroom_photo_store_generation(const char *key)
{
    int idx = photo_key_slot(key);
    if (idx < 0) {
        return 0;
    }
    store_lock();
    uint32_t gen = s_store.slots[idx].generation;
    store_unlock();
    return gen;
}

bool showroom_photo_store_copy(
    const char *key, struct showroom_photo_copy *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    int idx = photo_key_slot(key);
    if (idx < 0) {
        return false;
    }
    store_lock();
    const struct showroom_photo *slot = &s_store.slots[idx];
    out->generation = slot->generation;
    if (!photo_slot_matches(slot, key) || slot->jpeg_len == 0) {
        store_unlock();
        return false;
    }
    uint8_t *copy = photo_alloc(slot->jpeg_len);
    if (copy == NULL) {
        store_unlock();
        return false;
    }
    memcpy(copy, slot->jpeg, slot->jpeg_len);
    out->jpeg = copy;
    out->jpeg_len = slot->jpeg_len;
    out->w = slot->w;
    out->h = slot->h;
    out->has_lamp = slot->has_lamp;
    out->lamp_x = slot->lamp_x;
    out->lamp_y = slot->lamp_y;
    out->has_roi = slot->has_roi;
    memcpy(out->roi, slot->roi, sizeof(out->roi));
    out->has_focus = slot->has_focus;
    out->focus_x = slot->focus_x;
    store_unlock();
    return true;
}

void showroom_photo_copy_free(struct showroom_photo_copy *copy)
{
    if (copy == NULL) {
        return;
    }
    photo_free(copy->jpeg);
    memset(copy, 0, sizeof(*copy));
}

bool showroom_photo_store_has(const char *key)
{
    int idx = photo_key_slot(key);
    if (idx < 0) {
        return false;
    }
    store_lock();
    bool present = photo_slot_matches(&s_store.slots[idx], key);
    store_unlock();
    return present;
}

uint32_t showroom_photo_store_revision(void)
{
    store_lock();
    uint32_t rev = s_store_revision;
    store_unlock();
    return rev;
}

/* ── Marks drawn into the decoded pixels ─────────────────────────────────── */

#define MARK_THICKNESS 3
#define MARK_RADIUS   14 /* pixels, in the 400 x 225 photo */

static void mark_rect(
    uint16_t *px, int w, int h, int64_t x1, int64_t y1, int64_t x2, int64_t y2,
    int t, uint16_t color)
{
    if (x1 > x2) { int64_t tmp = x1; x1 = x2; x2 = tmp; }
    if (y1 > y2) { int64_t tmp = y1; y1 = y2; y2 = tmp; }
    if (x2 < 0 || y2 < 0 || x1 >= w || y1 >= h) {
        return;
    }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > w - 1) x2 = w - 1;
    if (y2 > h - 1) y2 = h - 1;
    for (int y = (int)y1; y <= (int)y2; y++) {
        bool row_edge = y < y1 + t || y > y2 - t;
        for (int x = (int)x1; x <= (int)x2; x++) {
            if (row_edge || x < x1 + t || x > x2 - t) {
                px[(size_t)y * (size_t)w + (size_t)x] = color;
            }
        }
    }
}

static void mark_ring(
    uint16_t *px, int w, int h, int64_t cx, int64_t cy, int r, int grow,
    uint16_t color)
{
    int span = r + grow + 1;
    if (cx < -span || cy < -span || cx > w - 1 + span || cy > h - 1 + span) {
        return;
    }
    int lo_x = span < -cx ? -span : (int)-cx;
    int hi_x = span < w - 1 - cx ? span : (int)(w - 1 - cx);
    int lo_y = span < -cy ? -span : (int)-cy;
    int hi_y = span < h - 1 - cy ? span : (int)(h - 1 - cy);

    int64_t outer = (int64_t)(2 * r + 2 * grow + 1) * (2 * r + 2 * grow + 1);
    int64_t inner = (int64_t)(2 * r - 2 * grow - 1) * (2 * r - 2 * grow - 1);
    for (int y = lo_y; y <= hi_y; y++) {
        uint16_t *row = px + (size_t)(cy + y) * (size_t)w;
        for (int x = lo_x; x <= hi_x; x++) {
            int64_t d2 = 4 * ((int64_t)x * x + (int64_t)y * y);
            if (d2 <= outer && d2 >= inner) {
                row[cx + x] = color;
            }
        }
    }
}

void showroom_photo_draw_marks(
    uint16_t *px, int w, int h, const struct showroom_photo_copy *photo)
{
    if (px == NULL || photo == NULL || w <= 0 || h <= 0) {
        return;
    }
    /* Dark outline first so marks read on both bright and dark pixels; ring on top. */
    if (photo->has_roi) {
        int64_t x1 = photo->roi[0], y1 = photo->roi[1];
        int64_t x2 = photo->roi[2], y2 = photo->roi[3];
        mark_rect(px, w, h, x1 - 1, y1 - 1, x2 + 1, y2 + 1,
                  MARK_THICKNESS + 2, SHOWROOM_PHOTO_MARK_EDGE);
        mark_rect(px, w, h, x1, y1, x2, y2, MARK_THICKNESS,
                  SHOWROOM_PHOTO_MARK_ROI);
    }
    if (photo->has_lamp) {
        mark_ring(px, w, h, photo->lamp_x, photo->lamp_y, MARK_RADIUS, 1,
                  SHOWROOM_PHOTO_MARK_EDGE);
        mark_ring(px, w, h, photo->lamp_x, photo->lamp_y, MARK_RADIUS, 0,
                  SHOWROOM_PHOTO_MARK_LAMP);
    }
}

/* ── Focus-centered crop and bilinear thumbnail scaling ──────────────────── */

bool showroom_photo_calc_crop(
    int32_t src_w,
    int32_t src_h,
    bool has_focus,
    int32_t focus_x,
    int32_t box_w,
    int32_t box_h,
    struct showroom_photo_crop *out)
{
    if (out == NULL || src_w <= 0 || src_h <= 0 || box_w <= 0 || box_h <= 0) {
        return false;
    }

    int64_t want_w = ((int64_t)src_h * box_w + box_h / 2) / box_h;
    if (want_w < 1) {
        want_w = 1;
    }
    if (want_w <= src_w) {
        out->src_w = (int32_t)want_w;
        out->dst_w = box_w;
        out->dst_h = box_h;
    } else {
        out->src_w = src_w;
        out->dst_h = box_h;
        int64_t fit_w = ((int64_t)src_w * box_h + src_h / 2) / src_h;
        if (fit_w < 1) {
            fit_w = 1;
        } else if (fit_w > box_w) {
            fit_w = box_w;
        }
        out->dst_w = (int32_t)fit_w;
    }

    int64_t cx = has_focus ? (int64_t)focus_x : (int64_t)(src_w / 2);
    int64_t x = cx - (int64_t)(out->src_w / 2);
    if (x < 0) {
        x = 0;
    } else if (x > (int64_t)(src_w - out->src_w)) {
        x = (int64_t)(src_w - out->src_w);
    }
    out->src_x = (int32_t)x;
    return true;
}

void showroom_photo_scale_crop(
    const uint16_t *src,
    int32_t src_w,
    int32_t src_h,
    const struct showroom_photo_crop *crop,
    uint16_t *dst)
{
    if (src == NULL || dst == NULL || crop == NULL ||
        src_w <= 0 || src_h <= 0 ||
        crop->src_w <= 0 || crop->src_x < 0 ||
        crop->src_x + crop->src_w > src_w ||
        crop->dst_w <= 0 || crop->dst_h <= 0) {
        return;
    }

    int64_t max_sx = (int64_t)(crop->src_w - 1) * 256;
    int64_t max_sy = (int64_t)(src_h - 1) * 256;

    for (int32_t dy = 0; dy < crop->dst_h; dy++) {
        int64_t sy_fp =
            (((int64_t)dy * 2 + 1) * src_h * 256) / ((int64_t)crop->dst_h * 2) - 128;
        if (sy_fp < 0) sy_fp = 0;
        if (sy_fp > max_sy) sy_fp = max_sy;
        int32_t y0 = (int32_t)(sy_fp >> 8);
        int32_t y1 = (y0 + 1 < src_h) ? y0 + 1 : y0;
        int32_t wy = (int32_t)(sy_fp & 0xFF);
        int32_t iwy = 256 - wy;

        const uint16_t *row0 = src + (size_t)y0 * (size_t)src_w + (size_t)crop->src_x;
        const uint16_t *row1 = src + (size_t)y1 * (size_t)src_w + (size_t)crop->src_x;
        uint16_t *out_row = dst + (size_t)dy * (size_t)crop->dst_w;

        for (int32_t dx = 0; dx < crop->dst_w; dx++) {
            int64_t sx_fp =
                (((int64_t)dx * 2 + 1) * crop->src_w * 256) / ((int64_t)crop->dst_w * 2) - 128;
            if (sx_fp < 0) sx_fp = 0;
            if (sx_fp > max_sx) sx_fp = max_sx;
            int32_t x0 = (int32_t)(sx_fp >> 8);
            int32_t x1 = (x0 + 1 < crop->src_w) ? x0 + 1 : x0;
            int32_t wx = (int32_t)(sx_fp & 0xFF);
            int32_t iwx = 256 - wx;

            uint16_t p00 = row0[x0], p01 = row0[x1];
            uint16_t p10 = row1[x0], p11 = row1[x1];

            int32_t w00 = iwx * iwy;
            int32_t w01 = wx * iwy;
            int32_t w10 = iwx * wy;
            int32_t w11 = wx * wy;

            uint32_t r = (uint32_t)(
                (((p00 >> 11) & 0x1F) * w00 + ((p01 >> 11) & 0x1F) * w01 +
                 ((p10 >> 11) & 0x1F) * w10 + ((p11 >> 11) & 0x1F) * w11 + 32768) >> 16);
            uint32_t g = (uint32_t)(
                (((p00 >> 5) & 0x3F) * w00 + ((p01 >> 5) & 0x3F) * w01 +
                 ((p10 >> 5) & 0x3F) * w10 + ((p11 >> 5) & 0x3F) * w11 + 32768) >> 16);
            uint32_t b = (uint32_t)(
                ((p00 & 0x1F) * w00 + (p01 & 0x1F) * w01 +
                 (p10 & 0x1F) * w10 + (p11 & 0x1F) * w11 + 32768) >> 16);

            out_row[dx] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}
