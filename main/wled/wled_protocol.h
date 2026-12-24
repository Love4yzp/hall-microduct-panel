#ifndef WLED_PROTOCOL_H
#define WLED_PROTOCOL_H

#include "view_data_types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Pure (no LVGL / ESP-IDF / MQTT) WLED payload, state, and throttle logic.
 * Callers provide the clock and any locking.
 */

/* Minimum spacing between brightness messages while the slider is dragged. */
#define WLED_BRI_THROTTLE_MS 200U
/* WLED coalesces its own feedback for up to 1 s, so an echo of an intermediate
 * value can arrive after the final command. Mismatches are ignored this long. */
#define WLED_ECHO_SETTLE_MS 1500U
/* Switching on never restores a level too dim to notice. */
#define WLED_RESTORE_MIN_BRI 32U
#define WLED_PAYLOAD_MAX 48

enum wled_cmd_kind {
    WLED_CMD_POWER = 0,  /* value: 0 / 1 */
    WLED_CMD_BRIGHTNESS, /* value: 0..255, 0 switches off */
    WLED_CMD_PRESET,     /* value: an id from WLED_PRESET_LIST */
};

enum wled_link {
    WLED_LINK_BROKER_OFFLINE = 0,
    WLED_LINK_WAITING, /* broker connected, strip has not reported yet */
    WLED_LINK_STRIP_OFFLINE,
    WLED_LINK_ONLINE,
};

struct wled_tracker {
    struct view_data_wled_state st;
    bool     echo_pending;
    uint8_t  echo_expected;
    uint64_t echo_deadline_ms;
};

bool wled_preset_is_valid(uint8_t id);

void wled_tracker_init(struct wled_tracker *t);

/* The functions below return true when the visible state changed. */
bool wled_tracker_on_broker(struct wled_tracker *t, bool connected);
bool wled_tracker_on_status(struct wled_tracker *t, const char *data, size_t len);
bool wled_tracker_on_brightness(
    struct wled_tracker *t, const char *data, size_t len, uint64_t now_ms);

/*
 * Format the JSON for a command against the current state.
 * Returns the payload length, or -1 for an invalid command or short buffer.
 */
int wled_tracker_format_cmd(
    const struct wled_tracker *t,
    const struct view_data_wled_cmd *cmd,
    char *buf,
    size_t buf_size);

/* Apply a command optimistically once it was handed to MQTT. */
void wled_tracker_commit_cmd(
    struct wled_tracker *t, const struct view_data_wled_cmd *cmd, uint64_t now_ms);

/* Leading-edge + trailing throttle holding only the newest value. */
struct wled_throttle {
    bool     pending;
    bool     sent_once;
    uint8_t  value;
    uint32_t last_sent_ms;
};

void wled_throttle_set(struct wled_throttle *t, uint8_t value);
/* True when a pending value is due; it is then consumed into *out. */
bool wled_throttle_poll(struct wled_throttle *t, uint32_t now_ms, uint8_t *out);
/* Like poll, but ignores the interval (slider released). */
bool wled_throttle_flush(struct wled_throttle *t, uint32_t now_ms, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif /* WLED_PROTOCOL_H */
