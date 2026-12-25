#include "showroom_protocol.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* ── Zero-allocation UTF-8 safe JSON scanner ─────────────────────────────── */

typedef struct {
    const char *s;
    size_t len;
    size_t pos;
    int depth;
} json_cursor_t;

#define JSON_MAX_DEPTH 16

static void j_skip_ws(json_cursor_t *c)
{
    while (c->pos < c->len) {
        char ch = c->s[c->pos];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            c->pos++;
        } else {
            break;
        }
    }
}

static bool j_peek(json_cursor_t *c, char *out)
{
    j_skip_ws(c);
    if (c->pos >= c->len) {
        return false;
    }
    *out = c->s[c->pos];
    return true;
}

static bool j_consume(json_cursor_t *c, char expected)
{
    j_skip_ws(c);
    if (c->pos < c->len && c->s[c->pos] == expected) {
        c->pos++;
        return true;
    }
    return false;
}

/* Append a Unicode codepoint as UTF-8 if it fits completely in dst[0..cap-1]. */
static void utf8_append(char *dst, size_t cap, size_t *out_len, uint32_t cp)
{
    if (dst == NULL || cap == 0 || *out_len + 1 >= cap) {
        return;
    }
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7FU) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FFU) {
        tmp[0] = (char)(0xC0U | (cp >> 6));
        tmp[1] = (char)(0x80U | (cp & 0x3FU));
        n = 2;
    } else if (cp <= 0xFFFFU) {
        tmp[0] = (char)(0xE0U | (cp >> 12));
        tmp[1] = (char)(0x80U | ((cp >> 6) & 0x3FU));
        tmp[2] = (char)(0x80U | (cp & 0x3FU));
        n = 3;
    } else if (cp <= 0x10FFFFU) {
        tmp[0] = (char)(0xF0U | (cp >> 18));
        tmp[1] = (char)(0x80U | ((cp >> 12) & 0x3FU));
        tmp[2] = (char)(0x80U | ((cp >> 6) & 0x3FU));
        tmp[3] = (char)(0x80U | (cp & 0x3FU));
        n = 4;
    } else {
        return;
    }
    if (*out_len + n < cap) {
        memcpy(dst + *out_len, tmp, n);
        *out_len += n;
        dst[*out_len] = '\0';
    }
}

/* Append raw UTF-8 bytes from src[0..n-1] without splitting a multibyte char. */
static void utf8_append_raw(
    char *dst, size_t cap, size_t *out_len, const char *src, size_t n)
{
    if (dst == NULL || cap == 0 || n == 0) {
        return;
    }
    size_t i = 0;
    while (i < n && *out_len + 1 < cap) {
        unsigned char b = (unsigned char)src[i];
        size_t char_len = 1;
        if ((b & 0x80U) == 0) {
            char_len = 1;
        } else if ((b & 0xE0U) == 0xC0U) {
            char_len = 2;
        } else if ((b & 0xF0U) == 0xE0U) {
            char_len = 3;
        } else if ((b & 0xF8U) == 0xF0U) {
            char_len = 4;
        } else {
            /* Invalid continuation byte: skip */
            i++;
            continue;
        }
        if (i + char_len > n) {
            break;
        }
        if (*out_len + char_len >= cap) {
            break;
        }
        memcpy(dst + *out_len, src + i, char_len);
        *out_len += char_len;
        i += char_len;
    }
    dst[*out_len] = '\0';
}

static bool hex4_parse(const char *p, uint32_t *out)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        char ch = p[i];
        uint32_t d;
        if (ch >= '0' && ch <= '9') {
            d = (uint32_t)(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            d = (uint32_t)(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            d = (uint32_t)(ch - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

static bool j_parse_string(json_cursor_t *c, char *dst, size_t cap)
{
    if (!j_consume(c, '"')) {
        return false;
    }
    size_t out_len = 0;
    if (dst != NULL && cap > 0) {
        dst[0] = '\0';
    }

    while (c->pos < c->len) {
        char ch = c->s[c->pos++];
        if (ch == '"') {
            return true;
        }
        if ((unsigned char)ch < 0x20U) {
            return false;
        }
        if (ch == '\\') {
            if (c->pos >= c->len) {
                return false;
            }
            char esc = c->s[c->pos++];
            switch (esc) {
                case '"':  utf8_append(dst, cap, &out_len, '"'); break;
                case '\\': utf8_append(dst, cap, &out_len, '\\'); break;
                case '/':  utf8_append(dst, cap, &out_len, '/'); break;
                case 'b':  utf8_append(dst, cap, &out_len, '\b'); break;
                case 'f':  utf8_append(dst, cap, &out_len, '\f'); break;
                case 'n':  utf8_append(dst, cap, &out_len, '\n'); break;
                case 'r':  utf8_append(dst, cap, &out_len, '\r'); break;
                case 't':  utf8_append(dst, cap, &out_len, '\t'); break;
                case 'u': {
                    if (c->pos + 4 > c->len) {
                        return false;
                    }
                    uint32_t cp = 0;
                    if (!hex4_parse(c->s + c->pos, &cp)) {
                        return false;
                    }
                    c->pos += 4;
                    /* Surrogate pair */
                    if (cp >= 0xD800U && cp <= 0xDBFFU &&
                        c->pos + 6 <= c->len &&
                        c->s[c->pos] == '\\' && c->s[c->pos + 1] == 'u') {
                        uint32_t low = 0;
                        if (hex4_parse(c->s + c->pos + 2, &low) &&
                            low >= 0xDC00U && low <= 0xDFFFU) {
                            c->pos += 6;
                            cp = 0x10000U + (((cp - 0xD800U) << 10) | (low - 0xDC00U));
                        }
                    }
                    utf8_append(dst, cap, &out_len, cp);
                    break;
                }
                default:
                    return false;
            }
        } else {
            /* Copy run of plain bytes (including UTF-8 multibyte sequences) */
            size_t start = c->pos - 1;
            while (c->pos < c->len &&
                   c->s[c->pos] != '"' &&
                   c->s[c->pos] != '\\' &&
                   (unsigned char)c->s[c->pos] >= 0x20U) {
                c->pos++;
            }
            utf8_append_raw(dst, cap, &out_len, c->s + start, c->pos - start);
        }
    }
    return false;
}

static bool j_parse_null(json_cursor_t *c)
{
    j_skip_ws(c);
    if (c->pos + 4 <= c->len && memcmp(c->s + c->pos, "null", 4) == 0) {
        c->pos += 4;
        return true;
    }
    return false;
}

static bool j_parse_bool(json_cursor_t *c, bool *out)
{
    j_skip_ws(c);
    if (c->pos + 4 <= c->len && memcmp(c->s + c->pos, "true", 4) == 0) {
        c->pos += 4;
        if (out) *out = true;
        return true;
    }
    if (c->pos + 5 <= c->len && memcmp(c->s + c->pos, "false", 5) == 0) {
        c->pos += 5;
        if (out) *out = false;
        return true;
    }
    return false;
}

static bool j_parse_number_double(json_cursor_t *c, double *out)
{
    j_skip_ws(c);
    if (c->pos >= c->len) {
        return false;
    }
    size_t start = c->pos;
    if (c->s[c->pos] == '-') {
        c->pos++;
    }
    if (c->pos >= c->len || !isdigit((unsigned char)c->s[c->pos])) {
        c->pos = start;
        return false;
    }
    while (c->pos < c->len && isdigit((unsigned char)c->s[c->pos])) {
        c->pos++;
    }
    if (c->pos < c->len && c->s[c->pos] == '.') {
        c->pos++;
        if (c->pos >= c->len || !isdigit((unsigned char)c->s[c->pos])) {
            c->pos = start;
            return false;
        }
        while (c->pos < c->len && isdigit((unsigned char)c->s[c->pos])) {
            c->pos++;
        }
    }
    if (c->pos < c->len && (c->s[c->pos] == 'e' || c->s[c->pos] == 'E')) {
        c->pos++;
        if (c->pos < c->len && (c->s[c->pos] == '+' || c->s[c->pos] == '-')) {
            c->pos++;
        }
        if (c->pos >= c->len || !isdigit((unsigned char)c->s[c->pos])) {
            c->pos = start;
            return false;
        }
        while (c->pos < c->len && isdigit((unsigned char)c->s[c->pos])) {
            c->pos++;
        }
    }

    size_t n = c->pos - start;
    if (n >= 64) {
        c->pos = start;
        return false;
    }
    char buf[64];
    memcpy(buf, c->s + start, n);
    buf[n] = '\0';
    errno = 0;
    char *end = NULL;
    double v = strtod(buf, &end);
    if (errno != 0 || end != buf + n || !isfinite(v)) {
        c->pos = start;
        return false;
    }
    if (out) {
        *out = v;
    }
    return true;
}

static bool j_parse_int32(json_cursor_t *c, int32_t *out)
{
    double v = 0.0;
    if (!j_parse_number_double(c, &v)) {
        return false;
    }
    if (out) {
        *out = (int32_t)v;
    }
    return true;
}

static bool j_parse_uint32(json_cursor_t *c, uint32_t *out)
{
    double v = 0.0;
    if (!j_parse_number_double(c, &v) || v < 0.0) {
        return false;
    }
    if (out) {
        *out = (uint32_t)v;
    }
    return true;
}

static bool j_skip_value(json_cursor_t *c);

static bool j_skip_object(json_cursor_t *c)
{
    if (c->depth >= JSON_MAX_DEPTH || !j_consume(c, '{')) {
        return false;
    }
    c->depth++;
    if (j_consume(c, '}')) {
        c->depth--;
        return true;
    }
    while (true) {
        if (!j_parse_string(c, NULL, 0) || !j_consume(c, ':') || !j_skip_value(c)) {
            c->depth--;
            return false;
        }
        if (j_consume(c, ',')) {
            continue;
        }
        bool ok = j_consume(c, '}');
        c->depth--;
        return ok;
    }
}

static bool j_skip_array(json_cursor_t *c)
{
    if (c->depth >= JSON_MAX_DEPTH || !j_consume(c, '[')) {
        return false;
    }
    c->depth++;
    if (j_consume(c, ']')) {
        c->depth--;
        return true;
    }
    while (true) {
        if (!j_skip_value(c)) {
            c->depth--;
            return false;
        }
        if (j_consume(c, ',')) {
            continue;
        }
        bool ok = j_consume(c, ']');
        c->depth--;
        return ok;
    }
}

static bool j_skip_value(json_cursor_t *c)
{
    char ch = 0;
    if (!j_peek(c, &ch)) {
        return false;
    }
    switch (ch) {
        case '{': return j_skip_object(c);
        case '[': return j_skip_array(c);
        case '"': return j_parse_string(c, NULL, 0);
        case 't':
        case 'f': return j_parse_bool(c, NULL);
        case 'n': return j_parse_null(c);
        default:  return j_parse_number_double(c, NULL);
    }
}

/* ── Enum string helpers ─────────────────────────────────────────────────── */

static enum showroom_state_kind parse_state_str(const char *s)
{
    if (strcmp(s, "IDLE") == 0)      return SHOWROOM_STATE_IDLE;
    if (strcmp(s, "PREFLIGHT") == 0) return SHOWROOM_STATE_PREFLIGHT;
    if (strcmp(s, "READY") == 0)     return SHOWROOM_STATE_READY;
    if (strcmp(s, "RUNNING") == 0)   return SHOWROOM_STATE_RUNNING;
    if (strcmp(s, "ABORTING") == 0)  return SHOWROOM_STATE_ABORTING;
    if (strcmp(s, "RESULT") == 0)    return SHOWROOM_STATE_RESULT;
    if (strcmp(s, "LOCKED") == 0)    return SHOWROOM_STATE_LOCKED;
    return SHOWROOM_STATE_UNKNOWN;
}

static enum showroom_result_kind parse_result_str(const char *s)
{
    if (strcmp(s, "PASS") == 0)       return SHOWROOM_RESULT_PASS;
    if (strcmp(s, "FAIL") == 0)       return SHOWROOM_RESULT_FAIL;
    if (strcmp(s, "INCOMPLETE") == 0) return SHOWROOM_RESULT_INCOMPLETE;
    if (strcmp(s, "ABORTED") == 0)    return SHOWROOM_RESULT_ABORTED;
    return SHOWROOM_RESULT_NONE;
}

const char *showroom_state_name(enum showroom_state_kind state)
{
    switch (state) {
        case SHOWROOM_STATE_IDLE:      return "IDLE";
        case SHOWROOM_STATE_PREFLIGHT: return "PREFLIGHT";
        case SHOWROOM_STATE_READY:     return "READY";
        case SHOWROOM_STATE_RUNNING:   return "RUNNING";
        case SHOWROOM_STATE_ABORTING:  return "ABORTING";
        case SHOWROOM_STATE_RESULT:    return "RESULT";
        case SHOWROOM_STATE_LOCKED:    return "LOCKED";
        case SHOWROOM_STATE_UNKNOWN:
        default:                       return "UNKNOWN";
    }
}

const char *showroom_result_name(enum showroom_result_kind result)
{
    switch (result) {
        case SHOWROOM_RESULT_PASS:       return "PASS";
        case SHOWROOM_RESULT_FAIL:       return "FAIL";
        case SHOWROOM_RESULT_INCOMPLETE: return "INCOMPLETE";
        case SHOWROOM_RESULT_ABORTED:    return "ABORTED";
        case SHOWROOM_RESULT_NONE:
        default:                         return "";
    }
}

const char *showroom_cmd_name(enum showroom_cmd_kind kind)
{
    switch (kind) {
        case SHOWROOM_CMD_PREFLIGHT:  return "preflight";
        case SHOWROOM_CMD_START:      return "start";
        case SHOWROOM_CMD_ABORT:      return "abort";
        case SHOWROOM_CMD_RESET:      return "reset";
        case SHOWROOM_CMD_UNLOCK:     return "unlock";
        case SHOWROOM_CMD_DUCK_RESET: return "duck_reset";
        case SHOWROOM_CMD_LIGHT:      return "light";
        default:                      return "";
    }
}

/* ── Domain sub-object parsers ───────────────────────────────────────────── */

static bool parse_preflight_item_obj(
    json_cursor_t *c, struct showroom_preflight_item *item)
{
    if (!j_consume(c, '{')) {
        return false;
    }
    memset(item, 0, sizeof(*item));
    item->present = true;
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[32];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "ok") == 0) {
            if (!j_parse_bool(c, &item->ok)) return false;
        } else if (strcmp(key, "msg") == 0) {
            if (j_parse_null(c)) {
                item->msg[0] = '\0';
            } else if (!j_parse_string(c, item->msg, sizeof(item->msg))) {
                return false;
            }
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

static bool parse_preflight_obj(
    json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[32];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "ok") == 0) {
            if (!j_parse_bool(c, &snap->preflight_ok)) return false;
        } else if (strcmp(key, "battery_v") == 0) {
            if (j_parse_null(c)) {
                snap->has_battery_v = false;
                snap->battery_v = 0.0f;
            } else {
                double v = 0.0;
                if (!j_parse_number_double(c, &v)) return false;
                snap->has_battery_v = true;
                snap->battery_v = (float)v;
            }
        } else if (strcmp(key, "items") == 0) {
            if (j_parse_null(c)) {
                /* keep empty */
            } else if (j_consume(c, '{')) {
                if (!j_consume(c, '}')) {
                    while (true) {
                        char ikey[24];
                        if (!j_parse_string(c, ikey, sizeof(ikey)) ||
                            !j_consume(c, ':')) {
                            return false;
                        }
                        if (strcmp(ikey, "duck") == 0) {
                            if (!parse_preflight_item_obj(c, &snap->pf_duck)) return false;
                        } else if (strcmp(ikey, "script") == 0) {
                            if (!parse_preflight_item_obj(c, &snap->pf_script)) return false;
                        } else if (strcmp(ikey, "cam_a") == 0) {
                            if (!parse_preflight_item_obj(c, &snap->pf_cam_a)) return false;
                        } else if (strcmp(ikey, "cam_b") == 0) {
                            if (!parse_preflight_item_obj(c, &snap->pf_cam_b)) return false;
                        } else if (strcmp(ikey, "light") == 0) {
                            if (!parse_preflight_item_obj(c, &snap->pf_light)) return false;
                        } else {
                            if (!j_skip_value(c)) return false;
                        }
                        if (j_consume(c, ',')) continue;
                        if (!j_consume(c, '}')) return false;
                        break;
                    }
                }
            } else {
                return false;
            }
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

static bool parse_modes_array(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (!j_consume(c, '[')) {
        return false;
    }
    snap->mode_count = 0;
    if (j_consume(c, ']')) {
        return true;
    }
    while (true) {
        if (!j_consume(c, '{')) {
            return false;
        }
        struct showroom_mode_info m;
        memset(&m, 0, sizeof(m));
        m.ok = true;
        if (!j_consume(c, '}')) {
            while (true) {
                char key[24];
                if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
                    return false;
                }
                if (strcmp(key, "key") == 0) {
                    if (!j_parse_string(c, m.key, sizeof(m.key))) return false;
                } else if (strcmp(key, "label") == 0) {
                    if (!j_parse_string(c, m.label, sizeof(m.label))) return false;
                } else if (strcmp(key, "eta_s") == 0) {
                    if (!j_parse_int32(c, &m.eta_s)) return false;
                } else if (strcmp(key, "ok") == 0) {
                    if (!j_parse_bool(c, &m.ok)) return false;
                } else if (strcmp(key, "msg") == 0) {
                    if (!j_parse_string(c, m.msg, sizeof(m.msg))) return false;
                } else {
                    if (!j_skip_value(c)) return false;
                }
                if (j_consume(c, ',')) continue;
                if (!j_consume(c, '}')) return false;
                break;
            }
        }
        if (snap->mode_count < SHOWROOM_MAX_MODES && m.key[0] != '\0') {
            snap->modes[snap->mode_count++] = m;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, ']');
    }
}

static bool parse_counts_obj(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[24];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "pass") == 0) {
            if (!j_parse_int32(c, &snap->count_pass)) return false;
        } else if (strcmp(key, "fail") == 0) {
            if (!j_parse_int32(c, &snap->count_fail)) return false;
        } else if (strcmp(key, "na") == 0) {
            if (!j_parse_int32(c, &snap->count_na)) return false;
        } else if (strcmp(key, "error") == 0) {
            if (!j_parse_int32(c, &snap->count_error)) return false;
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

/* Reason codes arrive most important first; the panel shows only that one. */
static bool parse_first_reason(json_cursor_t *c, char *dst, size_t cap)
{
    dst[0] = '\0';
    if (j_parse_null(c)) {
        return true;
    }
    if (!j_consume(c, '[')) {
        return false;
    }
    if (j_consume(c, ']')) {
        return true;
    }
    if (!j_parse_string(c, dst, cap)) {
        return false;
    }
    while (j_consume(c, ',')) {
        if (!j_skip_value(c)) return false;
    }
    return j_consume(c, ']');
}

static bool parse_failed_array(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        snap->failed_count = 0;
        return true;
    }
    if (!j_consume(c, '[')) {
        return false;
    }
    snap->failed_count = 0;
    if (j_consume(c, ']')) {
        return true;
    }
    while (true) {
        if (!j_consume(c, '{')) {
            return false;
        }
        struct showroom_failed_item item;
        memset(&item, 0, sizeof(item));
        if (!j_consume(c, '}')) {
            while (true) {
                char key[24];
                if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
                    return false;
                }
                if (strcmp(key, "key") == 0) {
                    if (!j_parse_string(c, item.key, sizeof(item.key))) return false;
                } else if (strcmp(key, "label") == 0) {
                    if (!j_parse_string(c, item.label, sizeof(item.label))) return false;
                } else if (strcmp(key, "result") == 0) {
                    if (!j_parse_string(c, item.result, sizeof(item.result))) return false;
                } else if (strcmp(key, "reasons") == 0) {
                    if (!parse_first_reason(c, item.reason, sizeof(item.reason))) return false;
                } else {
                    if (!j_skip_value(c)) return false;
                }
                if (j_consume(c, ',')) continue;
                if (!j_consume(c, '}')) return false;
                break;
            }
        }
        if (snap->failed_count < SHOWROOM_MAX_FAILED) {
            snap->failed[snap->failed_count++] = item;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, ']');
    }
}

static bool parse_run_obj(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        snap->has_run = false;
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    snap->has_run = true;
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[24];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "id") == 0) {
            if (!j_parse_string(c, snap->run_id, sizeof(snap->run_id))) return false;
        } else if (strcmp(key, "mode") == 0) {
            if (!j_parse_string(c, snap->run_mode, sizeof(snap->run_mode))) return false;
        } else if (strcmp(key, "elapsed_s") == 0) {
            double v = 0.0;
            if (!j_parse_number_double(c, &v)) return false;
            snap->elapsed_s = (float)v;
        } else if (strcmp(key, "eta_s") == 0) {
            if (!j_parse_int32(c, &snap->eta_s)) return false;
        } else if (strcmp(key, "stage") == 0) {
            if (j_parse_null(c)) {
                /* ok */
            } else if (j_consume(c, '{')) {
                if (!j_consume(c, '}')) {
                    while (true) {
                        char skey[24];
                        if (!j_parse_string(c, skey, sizeof(skey)) || !j_consume(c, ':')) {
                            return false;
                        }
                        if (strcmp(skey, "idx") == 0) {
                            if (!j_parse_int32(c, &snap->stage_idx)) return false;
                        } else if (strcmp(skey, "total") == 0) {
                            if (!j_parse_int32(c, &snap->stage_total)) return false;
                        } else if (strcmp(skey, "key") == 0) {
                            if (!j_parse_string(c, snap->stage_key, sizeof(snap->stage_key))) return false;
                        } else if (strcmp(skey, "label") == 0) {
                            if (!j_parse_string(c, snap->stage_label, sizeof(snap->stage_label))) return false;
                        } else {
                            if (!j_skip_value(c)) return false;
                        }
                        if (j_consume(c, ',')) continue;
                        if (!j_consume(c, '}')) return false;
                        break;
                    }
                }
            } else {
                return false;
            }
        } else if (strcmp(key, "step") == 0) {
            if (j_parse_null(c)) {
                /* ok */
            } else if (j_consume(c, '{')) {
                if (!j_consume(c, '}')) {
                    while (true) {
                        char skey[24];
                        if (!j_parse_string(c, skey, sizeof(skey)) || !j_consume(c, ':')) {
                            return false;
                        }
                        if (strcmp(skey, "idx") == 0) {
                            if (!j_parse_int32(c, &snap->step_idx)) return false;
                        } else if (strcmp(skey, "total") == 0) {
                            if (!j_parse_int32(c, &snap->step_total)) return false;
                        } else if (strcmp(skey, "key") == 0) {
                            if (!j_parse_string(c, snap->step_key, sizeof(snap->step_key))) return false;
                        } else if (strcmp(skey, "label") == 0) {
                            if (!j_parse_string(c, snap->step_label, sizeof(snap->step_label))) return false;
                        } else if (strcmp(skey, "cam") == 0) {
                            if (j_parse_null(c)) {
                                snap->step_cam[0] = '\0';
                            } else if (!j_parse_string(c, snap->step_cam, sizeof(snap->step_cam))) {
                                return false;
                            }
                        } else if (strcmp(skey, "attempt") == 0) {
                            if (!j_parse_int32(c, &snap->step_attempt)) return false;
                        } else if (strcmp(skey, "say") == 0) {
                            if (j_parse_null(c)) {
                                snap->step_say[0] = '\0';
                            } else if (!j_parse_string(c, snap->step_say, sizeof(snap->step_say))) {
                                return false;
                            }
                        } else {
                            if (!j_skip_value(c)) return false;
                        }
                        if (j_consume(c, ',')) continue;
                        if (!j_consume(c, '}')) return false;
                        break;
                    }
                }
            } else {
                return false;
            }
        } else if (strcmp(key, "counts") == 0) {
            if (!parse_counts_obj(c, snap)) return false;
        } else if (strcmp(key, "result") == 0) {
            char rbuf[24];
            if (j_parse_null(c)) {
                /* ok */
            } else if (j_parse_string(c, rbuf, sizeof(rbuf))) {
                enum showroom_result_kind rk = parse_result_str(rbuf);
                if (rk != SHOWROOM_RESULT_NONE) {
                    snap->has_result = true;
                    snap->result_kind = rk;
                }
            } else {
                return false;
            }
        } else if (strcmp(key, "failed") == 0) {
            if (!parse_failed_array(c, snap)) return false;
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

static bool parse_duck_obj(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[24];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "sn") == 0) {
            if (!j_parse_string(c, snap->duck_sn, sizeof(snap->duck_sn))) return false;
        } else if (strcmp(key, "name") == 0) {
            if (!j_parse_string(c, snap->duck_name, sizeof(snap->duck_name))) return false;
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

static bool parse_light_obj(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        snap->light_state = SHOWROOM_LIGHT_UNKNOWN;
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    snap->light_state = SHOWROOM_LIGHT_UNKNOWN;
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[24];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "on") == 0) {
            if (j_parse_null(c)) {
                snap->light_state = SHOWROOM_LIGHT_UNKNOWN;
            } else {
                bool on = false;
                if (!j_parse_bool(c, &on)) return false;
                snap->light_state = on ? SHOWROOM_LIGHT_ON : SHOWROOM_LIGHT_OFF;
            }
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

static bool parse_error_obj(json_cursor_t *c, struct showroom_snapshot *snap)
{
    if (j_parse_null(c)) {
        snap->has_error = false;
        snap->error_code[0] = '\0';
        snap->error_msg[0] = '\0';
        return true;
    }
    if (!j_consume(c, '{')) {
        return false;
    }
    snap->has_error = true;
    if (j_consume(c, '}')) {
        return true;
    }
    while (true) {
        char key[24];
        if (!j_parse_string(c, key, sizeof(key)) || !j_consume(c, ':')) {
            return false;
        }
        if (strcmp(key, "code") == 0) {
            if (!j_parse_string(c, snap->error_code, sizeof(snap->error_code))) return false;
        } else if (strcmp(key, "msg") == 0) {
            if (!j_parse_string(c, snap->error_msg, sizeof(snap->error_msg))) return false;
        } else {
            if (!j_skip_value(c)) return false;
        }
        if (j_consume(c, ',')) continue;
        return j_consume(c, '}');
    }
}

/* ── Public pure parsers ─────────────────────────────────────────────────── */

void showroom_snapshot_init(struct showroom_snapshot *snap)
{
    if (snap == NULL) {
        return;
    }
    memset(snap, 0, sizeof(*snap));
    snap->state = SHOWROOM_STATE_UNKNOWN;
    snap->result_kind = SHOWROOM_RESULT_NONE;
}

/* struct showroom_snapshot is several KB; parsers run on small MQTT/event
 * task stacks, so the scratch copy lives on the heap (PSRAM on device). */
static struct showroom_snapshot *snapshot_scratch_alloc(void)
{
#ifdef ESP_PLATFORM
    struct showroom_snapshot *p =
        heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p != NULL) {
        return p;
    }
#endif
    return malloc(sizeof(struct showroom_snapshot));
}

enum showroom_parse_result showroom_parse_state_json(
    const char *json, size_t len, struct showroom_snapshot *snap)
{
    if (json == NULL || snap == NULL || len == 0) {
        return SHOWROOM_PARSE_INVALID;
    }
    if (len > SHOWROOM_MAX_MSG_BYTES) {
        return SHOWROOM_PARSE_TOO_LARGE;
    }

    struct showroom_snapshot *next = snapshot_scratch_alloc();
    if (next == NULL) {
        return SHOWROOM_PARSE_INVALID;
    }
    showroom_snapshot_init(next);
    enum showroom_parse_result rc;

    json_cursor_t c = { .s = json, .len = len, .pos = 0, .depth = 0 };
    if (!j_consume(&c, '{')) {
        { rc = SHOWROOM_PARSE_INVALID; goto out; }
    }

    bool saw_version = false;
    int32_t version = 0;
    bool saw_seq = false;
    bool saw_state = false;
    bool truncated = false;

    if (!j_consume(&c, '}')) {
        while (true) {
            char key[32];
            if (!j_parse_string(&c, key, sizeof(key)) || !j_consume(&c, ':')) {
                { rc = SHOWROOM_PARSE_INVALID; goto out; }
            }
            if (strcmp(key, "v") == 0) {
                if (!j_parse_int32(&c, &version)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                saw_version = true;
            } else if (strcmp(key, "seq") == 0) {
                if (!j_parse_uint32(&c, &next->seq)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                saw_seq = true;
            } else if (strcmp(key, "boot_id") == 0) {
                if (j_parse_null(&c)) {
                    next->boot_id[0] = '\0';
                } else if (!j_parse_string(&c, next->boot_id, sizeof(next->boot_id))) {
                    { rc = SHOWROOM_PARSE_INVALID; goto out; }
                }
            } else if (strcmp(key, "state") == 0) {
                char sbuf[24];
                if (!j_parse_string(&c, sbuf, sizeof(sbuf))) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                next->state = parse_state_str(sbuf);
                saw_state = (next->state != SHOWROOM_STATE_UNKNOWN);
            } else if (strcmp(key, "modes") == 0) {
                if (!parse_modes_array(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "duck") == 0) {
                if (!parse_duck_obj(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "preflight") == 0) {
                if (!parse_preflight_obj(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "run") == 0) {
                if (!parse_run_obj(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "light") == 0) {
                if (!parse_light_obj(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "fail_streak") == 0) {
                if (!j_parse_int32(&c, &next->fail_streak)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "error") == 0) {
                if (!parse_error_obj(&c, next)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "truncated") == 0) {
                if (!j_parse_bool(&c, &truncated)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "dashboard_url") == 0) {
                if (j_parse_null(&c)) {
                    next->dashboard_url[0] = '\0';
                } else if (!j_parse_string(&c, next->dashboard_url, sizeof(next->dashboard_url))) {
                    { rc = SHOWROOM_PARSE_INVALID; goto out; }
                }
            } else {
                if (!j_skip_value(&c)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            }
            if (j_consume(&c, ',')) continue;
            if (!j_consume(&c, '}')) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            break;
        }
    }

    if (!saw_version || version != 1 || !saw_seq || !saw_state) {
        { rc = SHOWROOM_PARSE_INVALID; goto out; }
    }

    if (snap->has_state &&
        strcmp(snap->boot_id, next->boot_id) == 0 &&
        next->seq < snap->seq) {
        { rc = SHOWROOM_PARSE_STALE_SEQ; goto out; }
    }

    /* PROTOCOL.md 编码: a truncated message only carries identity fields.
     * Advance the seq baseline, keep everything else on screen. */
    if (truncated) {
        snap->seq = next->seq;
        memcpy(snap->boot_id, next->boot_id, sizeof(snap->boot_id));
        { rc = SHOWROOM_PARSE_OK; goto out; }
    }

    next->has_state = true;

    /* Preserve runtime link status and any matching $P/result data */
    next->mqtt_connected = snap->mqtt_connected;
    next->runner_online = snap->runner_online;
    next->offline_overlay = snap->offline_overlay;
    next->cmd_timeout = snap->cmd_timeout;
    next->notice_kind = snap->notice_kind;
    memcpy(next->notice_code, snap->notice_code, sizeof(next->notice_code));
    memcpy(next->notice_msg, snap->notice_msg, sizeof(next->notice_msg));

    if (next->has_result) {
        /* run.result / run.failed came directly from $P/state */
        next->result_duration_s = next->elapsed_s;
        memcpy(next->result_mode, next->run_mode, sizeof(next->result_mode));
        memcpy(next->result_run_id, next->run_id, sizeof(next->result_run_id));
    } else if (snap->has_result) {
        /* Never dress this run up with another run's result. */
        bool same_run = strcmp(next->run_id, snap->result_run_id) == 0 ||
                        (next->run_id[0] == '\0' && next->state == SHOWROOM_STATE_RESULT);
        if (same_run) {
            next->has_result = snap->has_result;
            memcpy(next->result_run_id, snap->result_run_id, sizeof(next->result_run_id));
            memcpy(next->result_mode, snap->result_mode, sizeof(next->result_mode));
            next->result_kind = snap->result_kind;
            next->result_duration_s = snap->result_duration_s;
            next->failed_count = snap->failed_count;
            memcpy(next->failed, snap->failed, sizeof(next->failed));
        }
    }

    /* Failures already collected from $P/step belong to the run, not to one snapshot. */
    if (next->failed_count == 0 && next->run_id[0] != '\0' &&
        strcmp(next->run_id, snap->run_id) == 0) {
        next->failed_count = snap->failed_count;
        memcpy(next->failed, snap->failed, sizeof(next->failed));
    }

    /* Fallback result derivation from counts if in RESULT without $P/result yet */
    if (next->state == SHOWROOM_STATE_RESULT && !next->has_result) {
        if (next->count_fail > 0) {
            next->result_kind = SHOWROOM_RESULT_FAIL;
        } else if (next->count_na > 0 || next->count_error > 0 || next->count_pass == 0) {
            next->result_kind = SHOWROOM_RESULT_INCOMPLETE;
        } else {
            next->result_kind = SHOWROOM_RESULT_PASS;
        }
        next->result_duration_s = next->elapsed_s;
        memcpy(next->result_mode, next->run_mode, sizeof(next->result_mode));
        memcpy(next->result_run_id, next->run_id, sizeof(next->result_run_id));
    }

    *snap = *next;
    { rc = SHOWROOM_PARSE_OK; goto out; }
out:
    free(next);
    return rc;
}

enum showroom_parse_result showroom_parse_result_json(
    const char *json, size_t len, struct showroom_snapshot *snap)
{
    if (json == NULL || snap == NULL || len == 0) {
        return SHOWROOM_PARSE_INVALID;
    }
    if (len > SHOWROOM_MAX_MSG_BYTES) {
        return SHOWROOM_PARSE_TOO_LARGE;
    }

    struct showroom_snapshot *tmp = snapshot_scratch_alloc();
    if (tmp == NULL) {
        return SHOWROOM_PARSE_INVALID;
    }
    showroom_snapshot_init(tmp);
    enum showroom_parse_result rc;

    json_cursor_t c = { .s = json, .len = len, .pos = 0, .depth = 0 };
    if (!j_consume(&c, '{')) {
        { rc = SHOWROOM_PARSE_INVALID; goto out; }
    }

    bool saw_version = false;
    int32_t version = 0;
    bool saw_result = false;

    if (!j_consume(&c, '}')) {
        while (true) {
            char key[24];
            if (!j_parse_string(&c, key, sizeof(key)) || !j_consume(&c, ':')) {
                { rc = SHOWROOM_PARSE_INVALID; goto out; }
            }
            if (strcmp(key, "v") == 0) {
                if (!j_parse_int32(&c, &version)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                saw_version = true;
            } else if (strcmp(key, "run_id") == 0) {
                if (!j_parse_string(&c, tmp->result_run_id, sizeof(tmp->result_run_id))) {
                    { rc = SHOWROOM_PARSE_INVALID; goto out; }
                }
            } else if (strcmp(key, "mode") == 0) {
                if (!j_parse_string(&c, tmp->result_mode, sizeof(tmp->result_mode))) {
                    { rc = SHOWROOM_PARSE_INVALID; goto out; }
                }
            } else if (strcmp(key, "result") == 0) {
                char rbuf[24];
                if (!j_parse_string(&c, rbuf, sizeof(rbuf))) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                tmp->result_kind = parse_result_str(rbuf);
                saw_result = (tmp->result_kind != SHOWROOM_RESULT_NONE);
            } else if (strcmp(key, "duration_s") == 0) {
                double v = 0.0;
                if (!j_parse_number_double(&c, &v)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
                tmp->result_duration_s = (float)v;
            } else if (strcmp(key, "counts") == 0) {
                if (!parse_counts_obj(&c, tmp)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else if (strcmp(key, "failed") == 0) {
                if (!parse_failed_array(&c, tmp)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            } else {
                if (!j_skip_value(&c)) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            }
            if (j_consume(&c, ',')) continue;
            if (!j_consume(&c, '}')) { rc = SHOWROOM_PARSE_INVALID; goto out; }
            break;
        }
    }

    if (!saw_version || version != 1 || !saw_result) {
        { rc = SHOWROOM_PARSE_INVALID; goto out; }
    }

    /* A retained result of another run must not overwrite the one on screen. */
    if (snap->has_run && snap->run_id[0] != '\0' &&
        strcmp(snap->run_id, tmp->result_run_id) != 0) {
        { rc = SHOWROOM_PARSE_STALE_SEQ; goto out; }
    }

    snap->has_result = true;
    memcpy(snap->result_run_id, tmp->result_run_id, sizeof(snap->result_run_id));
    memcpy(snap->result_mode, tmp->result_mode, sizeof(snap->result_mode));
    snap->result_kind = tmp->result_kind;
    snap->result_duration_s = tmp->result_duration_s;
    snap->failed_count = tmp->failed_count;
    memcpy(snap->failed, tmp->failed, sizeof(snap->failed));
    if (snap->state == SHOWROOM_STATE_RESULT && !snap->has_run) {
        snap->count_pass = tmp->count_pass;
        snap->count_fail = tmp->count_fail;
        snap->count_na = tmp->count_na;
        snap->count_error = tmp->count_error;
    }
    { rc = SHOWROOM_PARSE_OK; goto out; }
out:
    free(tmp);
    return rc;
}

enum showroom_parse_result showroom_parse_ack_json(
    const char *json, size_t len, struct showroom_ack *ack)
{
    if (json == NULL || ack == NULL || len == 0) {
        return SHOWROOM_PARSE_INVALID;
    }
    if (len > SHOWROOM_MAX_MSG_BYTES) {
        return SHOWROOM_PARSE_TOO_LARGE;
    }

    struct showroom_ack tmp;
    memset(&tmp, 0, sizeof(tmp));

    json_cursor_t c = { .s = json, .len = len, .pos = 0, .depth = 0 };
    if (!j_consume(&c, '{')) {
        return SHOWROOM_PARSE_INVALID;
    }

    bool saw_version = false;
    bool saw_id = false;
    bool saw_ok = false;

    if (!j_consume(&c, '}')) {
        while (true) {
            char key[24];
            if (!j_parse_string(&c, key, sizeof(key)) || !j_consume(&c, ':')) {
                return SHOWROOM_PARSE_INVALID;
            }
            if (strcmp(key, "v") == 0) {
                if (!j_parse_int32(&c, &tmp.version)) return SHOWROOM_PARSE_INVALID;
                saw_version = true;
            } else if (strcmp(key, "id") == 0) {
                if (!j_parse_string(&c, tmp.id, sizeof(tmp.id))) return SHOWROOM_PARSE_INVALID;
                saw_id = (tmp.id[0] != '\0');
            } else if (strcmp(key, "ok") == 0) {
                if (!j_parse_bool(&c, &tmp.ok)) return SHOWROOM_PARSE_INVALID;
                saw_ok = true;
            } else if (strcmp(key, "code") == 0) {
                if (!j_parse_string(&c, tmp.code, sizeof(tmp.code))) return SHOWROOM_PARSE_INVALID;
            } else if (strcmp(key, "state") == 0) {
                char sbuf[24];
                if (!j_parse_string(&c, sbuf, sizeof(sbuf))) return SHOWROOM_PARSE_INVALID;
                tmp.state = parse_state_str(sbuf);
            } else if (strcmp(key, "msg") == 0) {
                if (j_parse_null(&c)) {
                    tmp.msg[0] = '\0';
                } else if (!j_parse_string(&c, tmp.msg, sizeof(tmp.msg))) {
                    return SHOWROOM_PARSE_INVALID;
                }
            } else {
                if (!j_skip_value(&c)) return SHOWROOM_PARSE_INVALID;
            }
            if (j_consume(&c, ',')) continue;
            if (!j_consume(&c, '}')) return SHOWROOM_PARSE_INVALID;
            break;
        }
    }

    if (!saw_version || tmp.version != 1 || !saw_id || !saw_ok) {
        return SHOWROOM_PARSE_INVALID;
    }

    *ack = tmp;
    return SHOWROOM_PARSE_OK;
}

/* ── Command JSON formatter ──────────────────────────────────────────────── */

static bool is_safe_json_token(const char *s)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    for (const char *p = s; *p != '\0'; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch < 0x20U || ch == '"' || ch == '\\') {
            return false;
        }
    }
    return true;
}

int showroom_format_cmd_json(
    char *out,
    size_t out_size,
    uint32_t cmd_seq,
    const struct showroom_cmd *cmd,
    char *out_id,
    size_t out_id_size)
{
    if (out == NULL || out_size == 0 || cmd == NULL) {
        return -1;
    }
    const char *cmd_str = showroom_cmd_name(cmd->kind);
    if (cmd_str[0] == '\0') {
        return -1;
    }

    char id_buf[24];
    snprintf(id_buf, sizeof(id_buf), "p-%06u", (unsigned)cmd_seq);
    if (out_id != NULL && out_id_size > 0) {
        snprintf(out_id, out_id_size, "%s", id_buf);
    }

    int written = -1;
    if (cmd->kind == SHOWROOM_CMD_START) {
        if (!is_safe_json_token(cmd->mode)) {
            return -1;
        }
        written = snprintf(
            out,
            out_size,
            "{\"v\":1,\"id\":\"%s\",\"cmd\":\"start\",\"mode\":\"%s\",\"from\":\"panel\"}",
            id_buf,
            cmd->mode);
    } else if (cmd->kind == SHOWROOM_CMD_LIGHT) {
        written = snprintf(
            out,
            out_size,
            "{\"v\":1,\"id\":\"%s\",\"cmd\":\"light\",\"on\":%s,\"from\":\"panel\"}",
            id_buf,
            cmd->on ? "true" : "false");
    } else {
        written = snprintf(
            out,
            out_size,
            "{\"v\":1,\"id\":\"%s\",\"cmd\":\"%s\",\"from\":\"panel\"}",
            id_buf,
            cmd_str);
    }

    if (written < 0 || (size_t)written >= out_size) {
        return -1;
    }
    return written;
}

/* ── Pure tracker state machine ──────────────────────────────────────────── */

static bool recompute_offline(struct showroom_tracker *t, uint64_t now_ms)
{
    bool heartbeat_stale = false;
    if (t->snap.state == SHOWROOM_STATE_RUNNING && t->has_running_heartbeat) {
        if (now_ms >= t->last_running_state_ms &&
            (now_ms - t->last_running_state_ms) > SHOWROOM_RUNNING_HEARTBEAT_TIMEOUT_MS) {
            heartbeat_stale = true;
        }
    }

    bool offline = !t->runner_online || heartbeat_stale;
    bool changed = (t->snap.offline_overlay != offline ||
                    t->snap.runner_online != t->runner_online);
    t->snap.runner_online = t->runner_online;
    t->snap.offline_overlay = offline;
    return changed;
}

void showroom_tracker_init(struct showroom_tracker *tracker)
{
    if (tracker == NULL) {
        return;
    }
    memset(tracker, 0, sizeof(*tracker));
    showroom_snapshot_init(&tracker->snap);
    tracker->snap.offline_overlay = true;
}

bool showroom_tracker_on_mqtt_connected(
    struct showroom_tracker *tracker, bool connected)
{
    if (tracker == NULL) {
        return false;
    }
    bool changed = (tracker->snap.mqtt_connected != connected);
    tracker->snap.mqtt_connected = connected;
    if (!connected) {
        tracker->runner_online = false;
        tracker->snap.runner_online = false;
        if (!tracker->snap.offline_overlay) {
            tracker->snap.offline_overlay = true;
            changed = true;
        }
    }
    return changed;
}

bool showroom_tracker_on_runner_online(
    struct showroom_tracker *tracker,
    const char *payload,
    size_t len,
    uint64_t now_ms)
{
    if (tracker == NULL || payload == NULL) {
        return false;
    }
    while (len > 0 && isspace((unsigned char)payload[0])) {
        payload++;
        len--;
    }
    while (len > 0 && isspace((unsigned char)payload[len - 1])) {
        len--;
    }

    bool online = (len == 1 && payload[0] == '1');
    bool was_online = tracker->runner_online;
    tracker->runner_online_known = true;
    tracker->runner_online = online;

    /* Redundant seq baseline reset on runner/online 0->1 (boot_id is primary). */
    if (online && !was_online) {
        tracker->snap.has_state = false;
        tracker->snap.seq = 0;
        tracker->snap.boot_id[0] = '\0';
        tracker->has_running_heartbeat = false;
    }

    return recompute_offline(tracker, now_ms);
}

enum showroom_parse_result showroom_tracker_on_state(
    struct showroom_tracker *tracker,
    const char *json,
    size_t len,
    uint64_t now_ms)
{
    if (tracker == NULL) {
        return SHOWROOM_PARSE_INVALID;
    }
    enum showroom_parse_result res =
        showroom_parse_state_json(json, len, &tracker->snap);
    if (res != SHOWROOM_PARSE_OK) {
        return res;
    }

    if (tracker->snap.state == SHOWROOM_STATE_RUNNING) {
        tracker->has_running_heartbeat = true;
        tracker->last_running_state_ms = now_ms;
    } else {
        tracker->has_running_heartbeat = false;
    }

    /* Receiving a live state snapshot implies runner is reachable if online topic hasn't explicitly said "0". */
    if (!tracker->runner_online_known) {
        tracker->runner_online = true;
    }

    recompute_offline(tracker, now_ms);
    return SHOWROOM_PARSE_OK;
}

enum showroom_parse_result showroom_tracker_on_result(
    struct showroom_tracker *tracker, const char *json, size_t len)
{
    if (tracker == NULL) {
        return SHOWROOM_PARSE_INVALID;
    }
    return showroom_parse_result_json(json, len, &tracker->snap);
}

enum showroom_parse_result showroom_tracker_on_step(
    struct showroom_tracker *tracker, const char *json, size_t len)
{
    if (tracker == NULL || json == NULL || len == 0) {
        return SHOWROOM_PARSE_INVALID;
    }
    if (len > SHOWROOM_MAX_MSG_BYTES) {
        return SHOWROOM_PARSE_TOO_LARGE;
    }

    struct showroom_failed_item item;
    memset(&item, 0, sizeof(item));
    char run_id[sizeof(tracker->snap.run_id)] = "";
    int32_t version = 0;

    json_cursor_t c = { .s = json, .len = len, .pos = 0, .depth = 0 };
    if (!j_consume(&c, '{')) {
        return SHOWROOM_PARSE_INVALID;
    }
    do {
        char key[24];
        if (!j_parse_string(&c, key, sizeof(key)) || !j_consume(&c, ':')) {
            return SHOWROOM_PARSE_INVALID;
        }
        bool ok;
        if (strcmp(key, "v") == 0) {
            ok = j_parse_int32(&c, &version);
        } else if (strcmp(key, "run_id") == 0) {
            ok = j_parse_string(&c, run_id, sizeof(run_id));
        } else if (strcmp(key, "key") == 0) {
            ok = j_parse_string(&c, item.key, sizeof(item.key));
        } else if (strcmp(key, "label") == 0) {
            ok = j_parse_string(&c, item.label, sizeof(item.label));
        } else if (strcmp(key, "result") == 0) {
            ok = j_parse_string(&c, item.result, sizeof(item.result));
        } else if (strcmp(key, "reasons") == 0) {
            ok = parse_first_reason(&c, item.reason, sizeof(item.reason));
        } else {
            ok = j_skip_value(&c);
        }
        if (!ok) {
            return SHOWROOM_PARSE_INVALID;
        }
    } while (j_consume(&c, ','));
    if (!j_consume(&c, '}') || version != 1 || item.key[0] == '\0') {
        return SHOWROOM_PARSE_INVALID;
    }

    struct showroom_snapshot *snap = &tracker->snap;
    bool failed = strcmp(item.result, "FAIL") == 0 || strcmp(item.result, "NA") == 0 ||
                  strcmp(item.result, "ERROR") == 0;
    if (!failed || snap->state != SHOWROOM_STATE_RUNNING ||
        strcmp(run_id, snap->run_id) != 0 ||
        snap->failed_count >= SHOWROOM_MAX_FAILED) {
        return SHOWROOM_PARSE_STALE_SEQ;
    }
    for (uint8_t i = 0; i < snap->failed_count; i++) {
        if (strcmp(snap->failed[i].key, item.key) == 0) {
            return SHOWROOM_PARSE_STALE_SEQ; /* QoS 1 redelivery */
        }
    }
    snap->failed[snap->failed_count++] = item;
    return SHOWROOM_PARSE_OK;
}

enum showroom_parse_result showroom_tracker_on_ack(
    struct showroom_tracker *tracker, const char *json, size_t len)
{
    if (tracker == NULL) {
        return SHOWROOM_PARSE_INVALID;
    }
    struct showroom_ack ack;
    enum showroom_parse_result res = showroom_parse_ack_json(json, len, &ack);
    if (res != SHOWROOM_PARSE_OK) {
        return res;
    }

    if (tracker->pending_ack && strcmp(tracker->pending_cmd_id, ack.id) == 0) {
        tracker->pending_ack = false;
        tracker->snap.cmd_timeout = false;
        tracker->notice_since_ms = 0;
        if (ack.ok || strcmp(ack.code, "REJECTED_STATE") == 0) {
            tracker->snap.notice_kind = SHOWROOM_NOTICE_NONE;
            tracker->snap.notice_code[0] = '\0';
            tracker->snap.notice_msg[0] = '\0';
        } else if (strcmp(ack.code, "BUSY") == 0) {
            tracker->snap.notice_kind = SHOWROOM_NOTICE_BUSY;
            tracker->snap.notice_code[0] = '\0';
            snprintf(
                tracker->snap.notice_msg,
                sizeof(tracker->snap.notice_msg),
                "控制器忙碌，请稍后重试");
        } else if (strcmp(ack.code, "MODE_UNAVAILABLE") == 0) {
            /* ack.msg carries raw device errors; the row and maintenance page explain them */
            tracker->snap.notice_kind = SHOWROOM_NOTICE_MODE_UNAVAILABLE;
            tracker->snap.notice_code[0] = '\0';
            snprintf(
                tracker->snap.notice_msg,
                sizeof(tracker->snap.notice_msg),
                "设备异常，这一项暂时不能开始");
        } else if (ack.msg[0] != '\0') {
            tracker->snap.notice_kind = SHOWROOM_NOTICE_RAW_MSG;
            tracker->snap.notice_code[0] = '\0';
            snprintf(
                tracker->snap.notice_msg,
                sizeof(tracker->snap.notice_msg),
                "%s",
                ack.msg);
        } else {
            tracker->snap.notice_kind = SHOWROOM_NOTICE_REJECTED_CODE;
            snprintf(
                tracker->snap.notice_code,
                sizeof(tracker->snap.notice_code),
                "%s",
                ack.code);
            snprintf(
                tracker->snap.notice_msg,
                sizeof(tracker->snap.notice_msg),
                "命令被拒绝 (%s)",
                ack.code);
        }
    }
    return SHOWROOM_PARSE_OK;
}

int showroom_tracker_prepare_cmd(
    struct showroom_tracker *tracker,
    const struct showroom_cmd *cmd,
    uint64_t now_ms,
    char *out_json,
    size_t out_size)
{
    if (tracker == NULL || cmd == NULL) {
        return -1;
    }
    tracker->next_cmd_seq++;
    char cmd_id[36];
    int n = showroom_format_cmd_json(
        out_json, out_size, tracker->next_cmd_seq, cmd, cmd_id, sizeof(cmd_id));
    if (n < 0) {
        return -1;
    }

    tracker->pending_ack = true;
    snprintf(tracker->pending_cmd_id, sizeof(tracker->pending_cmd_id), "%s", cmd_id);
    tracker->pending_cmd_ms = now_ms;
    tracker->snap.cmd_timeout = false;
    tracker->snap.notice_kind = SHOWROOM_NOTICE_NONE;
    tracker->snap.notice_code[0] = '\0';
    tracker->snap.notice_msg[0] = '\0';
    return n;
}

void showroom_tracker_cmd_not_sent(struct showroom_tracker *tracker)
{
    if (tracker == NULL) {
        return;
    }
    tracker->pending_ack = false;
    tracker->notice_since_ms = 0;
    tracker->snap.notice_kind = SHOWROOM_NOTICE_CMD_NOT_SENT;
    tracker->snap.notice_code[0] = '\0';
    snprintf(
        tracker->snap.notice_msg,
        sizeof(tracker->snap.notice_msg),
        "命令没有发出，请检查网络");
}

bool showroom_tracker_tick(struct showroom_tracker *tracker, uint64_t now_ms)
{
    if (tracker == NULL) {
        return false;
    }
    bool changed = false;

    if (tracker->snap.notice_msg[0] != '\0' ||
        tracker->snap.notice_kind != SHOWROOM_NOTICE_NONE) {
        if (tracker->notice_since_ms == 0) {
            tracker->notice_since_ms = now_ms;
        } else if (now_ms - tracker->notice_since_ms >= SHOWROOM_NOTICE_MS) {
            tracker->snap.notice_kind = SHOWROOM_NOTICE_NONE;
            tracker->snap.notice_code[0] = '\0';
            tracker->snap.notice_msg[0] = '\0';
            tracker->snap.cmd_timeout = false;
            changed = true;
        }
    }

    if (tracker->pending_ack &&
        now_ms >= tracker->pending_cmd_ms &&
        (now_ms - tracker->pending_cmd_ms) >= SHOWROOM_ACK_TIMEOUT_MS) {
        tracker->pending_ack = false;
        tracker->snap.cmd_timeout = true;
        tracker->notice_since_ms = now_ms;
        tracker->snap.notice_kind = SHOWROOM_NOTICE_ACK_TIMEOUT;
        tracker->snap.notice_code[0] = '\0';
        snprintf(
            tracker->snap.notice_msg,
            sizeof(tracker->snap.notice_msg),
            "控制器未响应");
        changed = true;
    }

    if (recompute_offline(tracker, now_ms)) {
        changed = true;
    }
    return changed;
}
