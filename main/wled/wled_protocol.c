#include "wled_protocol.h"

#include "wled_presets.h"

#include <stdio.h>
#include <string.h>

bool wled_preset_is_valid(uint8_t id)
{
#define X(preset_id, title, subtitle, color) \
    if (id == (preset_id)) {                 \
        return true;                         \
    }
    WLED_PRESET_LIST(X)
#undef X
    return false;
}

void wled_tracker_init(struct wled_tracker *t)
{
    memset(t, 0, sizeof(*t));
    t->st.link = WLED_LINK_BROKER_OFFLINE;
}

static bool set_link(struct wled_tracker *t, enum wled_link link)
{
    if (t->st.link == link) {
        return false;
    }
    t->st.link = (uint8_t)link;
    if (link != WLED_LINK_ONLINE) {
        /* Anything may happen to the strip while we cannot hear from it. */
        t->st.known = false;
        t->st.preset = 0;
        t->echo_pending = false;
    }
    return true;
}

bool wled_tracker_on_broker(struct wled_tracker *t, bool connected)
{
    if (!connected) {
        return set_link(t, WLED_LINK_BROKER_OFFLINE);
    }
    return t->st.link == WLED_LINK_BROKER_OFFLINE
        ? set_link(t, WLED_LINK_WAITING) : false;
}

bool wled_tracker_on_status(struct wled_tracker *t, const char *data, size_t len)
{
    if (data == NULL) {
        return false;
    }
    if (len == 6 && memcmp(data, "online", 6) == 0) {
        return set_link(t, WLED_LINK_ONLINE);
    }
    if (len == 7 && memcmp(data, "offline", 7) == 0) {
        return set_link(t, WLED_LINK_STRIP_OFFLINE);
    }
    return false;
}

bool wled_tracker_on_brightness(
    struct wled_tracker *t, const char *data, size_t len, uint64_t now_ms)
{
    if (data == NULL || len == 0 || len > 3) {
        return false;
    }
    unsigned bri = 0;
    for (size_t i = 0; i < len; i++) {
        if (data[i] < '0' || data[i] > '9') {
            return false;
        }
        bri = bri * 10U + (unsigned)(data[i] - '0');
    }
    if (bri > 255U) {
        return false;
    }

    if (t->echo_pending) {
        if (bri != t->echo_expected && now_ms < t->echo_deadline_ms) {
            return false;
        }
        t->echo_pending = false;
    }

    struct view_data_wled_state before = t->st;
    t->st.link = WLED_LINK_ONLINE;
    t->st.known = true;
    t->st.on = bri > 0;
    if (bri > 0) {
        t->st.bri = (uint8_t)bri;
    }
    return before.link != t->st.link || before.known != t->st.known ||
           before.on != t->st.on || before.bri != t->st.bri;
}

static uint8_t restore_brightness(const struct wled_tracker *t)
{
    return t->st.bri != 0 && t->st.bri < WLED_RESTORE_MIN_BRI
        ? (uint8_t)WLED_RESTORE_MIN_BRI : t->st.bri;
}

int wled_tracker_format_cmd(
    const struct wled_tracker *t,
    const struct view_data_wled_cmd *cmd,
    char *buf,
    size_t buf_size)
{
    if (t == NULL || cmd == NULL || buf == NULL || buf_size == 0) {
        return -1;
    }

    int n = -1;
    uint8_t bri = cmd->value;
    switch (cmd->kind) {
        case WLED_CMD_PRESET:
            if (!wled_preset_is_valid(cmd->value)) {
                return -1;
            }
            n = snprintf(buf, buf_size, "{\"ps\":%u}", (unsigned)cmd->value);
            break;
        case WLED_CMD_POWER:
            bri = cmd->value ? restore_brightness(t) : 0;
            if (cmd->value && bri == 0) { /* level never reported */
                n = snprintf(buf, buf_size, "{\"on\":true}");
                break;
            }
            /* fall through */
        case WLED_CMD_BRIGHTNESS:
            /* {"on":true,"bri":0} would make WLED toggle back on. */
            n = bri == 0
                ? snprintf(buf, buf_size, "{\"on\":false}")
                : snprintf(buf, buf_size, "{\"on\":true,\"bri\":%u}", (unsigned)bri);
            break;
        default:
            return -1;
    }
    return n > 0 && (size_t)n < buf_size ? n : -1;
}

void wled_tracker_commit_cmd(
    struct wled_tracker *t, const struct view_data_wled_cmd *cmd, uint64_t now_ms)
{
    if (t->st.link != WLED_LINK_ONLINE && t->st.link != WLED_LINK_WAITING) {
        return;
    }

    uint8_t bri = cmd->value;
    switch (cmd->kind) {
        case WLED_CMD_PRESET:
            t->st.preset = cmd->value;
            t->st.on = true;
            t->echo_pending = false; /* the preset decides its brightness */
            break;
        case WLED_CMD_POWER:
            bri = cmd->value ? restore_brightness(t) : 0;
            /* fall through */
        case WLED_CMD_BRIGHTNESS:
            t->st.on = bri > 0 || (cmd->kind == WLED_CMD_POWER && cmd->value);
            if (bri > 0) {
                t->st.bri = bri;
            }
            t->echo_pending = bri > 0 || !t->st.on;
            t->echo_expected = bri;
            t->echo_deadline_ms = now_ms + WLED_ECHO_SETTLE_MS;
            break;
        default:
            return;
    }
    t->st.known = true;
}

void wled_throttle_set(struct wled_throttle *t, uint8_t value)
{
    t->value = value;
    t->pending = true;
}

bool wled_throttle_flush(struct wled_throttle *t, uint32_t now_ms, uint8_t *out)
{
    if (!t->pending) {
        return false;
    }
    t->pending = false;
    t->sent_once = true;
    t->last_sent_ms = now_ms;
    *out = t->value;
    return true;
}

bool wled_throttle_poll(struct wled_throttle *t, uint32_t now_ms, uint8_t *out)
{
    if (t->sent_once && (uint32_t)(now_ms - t->last_sent_ms) < WLED_BRI_THROTTLE_MS) {
        return false;
    }
    return wled_throttle_flush(t, now_ms, out);
}
