#!/usr/bin/env python3
"""Host-side tests for main/wled: payloads, throttle, state, and MQTT model."""

from __future__ import annotations

import unittest
from pathlib import Path

from host_test_helper import compile_and_run_c_test


ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT / "main"
WLED_DIR = MAIN / "wled"

PROTOCOL_HARNESS = r"""
#include "wled_protocol.h"

#include <assert.h>
#include <string.h>

static struct wled_tracker t;
static char buf[WLED_PAYLOAD_MAX];

static struct view_data_wled_cmd mk(uint8_t kind, uint8_t value)
{
    return (struct view_data_wled_cmd){.kind = kind, .value = value};
}

static void expect_json(uint8_t kind, uint8_t value, const char *json)
{
    struct view_data_wled_cmd cmd = mk(kind, value);
    int n = wled_tracker_format_cmd(&t, &cmd, buf, sizeof(buf));
    assert(n == (int)strlen(json));
    assert(strcmp(buf, json) == 0);
}

static void expect_invalid(uint8_t kind, uint8_t value)
{
    struct view_data_wled_cmd cmd = mk(kind, value);
    assert(wled_tracker_format_cmd(&t, &cmd, buf, sizeof(buf)) == -1);
}

static bool bri(const char *s, uint64_t now)
{
    return wled_tracker_on_brightness(&t, s, strlen(s), now);
}

static void commit(uint8_t kind, uint8_t value, uint64_t now)
{
    struct view_data_wled_cmd cmd = mk(kind, value);
    wled_tracker_commit_cmd(&t, &cmd, now);
}

static void online(void)
{
    wled_tracker_init(&t);
    assert(wled_tracker_on_broker(&t, true));
    assert(t.st.link == WLED_LINK_WAITING);
    assert(wled_tracker_on_status(&t, "online", 6));
    assert(t.st.link == WLED_LINK_ONLINE);
}

static void test_payloads(void)
{
    online();
    expect_json(WLED_CMD_POWER, 1, "{\"on\":true}"); /* level unknown */
    expect_json(WLED_CMD_POWER, 0, "{\"on\":false}");
    expect_json(WLED_CMD_BRIGHTNESS, 0, "{\"on\":false}");
    expect_json(WLED_CMD_BRIGHTNESS, 1, "{\"on\":true,\"bri\":1}");
    expect_json(WLED_CMD_BRIGHTNESS, 255, "{\"on\":true,\"bri\":255}");
    assert(bri("180", 0));
    expect_json(WLED_CMD_POWER, 1, "{\"on\":true,\"bri\":180}");
    assert(bri("3", 0));
    expect_json(WLED_CMD_POWER, 1, "{\"on\":true,\"bri\":32}");
    expect_invalid(99, 1);

    struct view_data_wled_cmd cmd = mk(WLED_CMD_BRIGHTNESS, 255);
    char tiny[8];
    assert(wled_tracker_format_cmd(&t, &cmd, tiny, sizeof(tiny)) == -1);
}

static void test_preset_bounds(void)
{
    online();
    for (uint8_t id = 1; id <= 6; id++) {
        char want[] = "{\"ps\":0}";
        want[6] = (char)('0' + id);
        expect_json(WLED_CMD_PRESET, id, want);
    }
    expect_invalid(WLED_CMD_PRESET, 0);
    expect_invalid(WLED_CMD_PRESET, 7);
    expect_invalid(WLED_CMD_PRESET, 255);
}

static void test_throttle_drag(void)
{
    struct wled_throttle th = {0};
    uint8_t out = 0;
    int sent = 0;
    uint32_t last = 0;
    /* Start just below the tick wrap: a 1 s drag at ~60 Hz crosses it. */
    uint32_t start = UINT32_MAX - 400U;

    assert(!wled_throttle_poll(&th, start, &out));
    for (uint32_t ms = 0; ms < 1000; ms += 16) {
        uint32_t now = start + ms;
        wled_throttle_set(&th, (uint8_t)(ms / 4));
        if (wled_throttle_poll(&th, now, &out)) {
            assert(sent == 0 || (uint32_t)(now - last) >= WLED_BRI_THROTTLE_MS);
            assert(out == ms / 4); /* newest value, not a queued one */
            last = now;
            sent++;
        }
    }
    assert(sent == 5);

    wled_throttle_set(&th, 77);
    assert(!wled_throttle_poll(&th, last + 1, &out));
    assert(wled_throttle_flush(&th, last + 2, &out) && out == 77);
    assert(!wled_throttle_flush(&th, last + 3, &out)); /* only once */

    /* Finger held still: the pending value still goes out when due. */
    wled_throttle_set(&th, 78);
    assert(!wled_throttle_poll(&th, last + 100, &out));
    assert(wled_throttle_poll(&th, last + 202, &out) && out == 78);
}

static void test_feedback(void)
{
    online();
    assert(!bri("", 0) && !bri("256", 0) && !bri("12a", 0) && !bri("1234", 0));
    assert(!t.st.known);
    assert(bri("120", 0) && t.st.known && t.st.on && t.st.bri == 120);
    assert(!bri("120", 0));
    assert(bri("0", 0) && !t.st.on && t.st.bri == 120); /* level remembered */

    /* A late echo of an intermediate drag value must not move the slider. */
    commit(WLED_CMD_BRIGHTNESS, 200, 1000);
    assert(!bri("90", 1100) && t.st.bri == 200);
    assert(!bri("200", 1200));
    assert(bri("90", 1300) && t.st.bri == 90); /* settled: other controllers win */
    commit(WLED_CMD_BRIGHTNESS, 200, 2000);
    assert(bri("90", 2000 + WLED_ECHO_SETTLE_MS) && t.st.bri == 90);

    commit(WLED_CMD_PRESET, 4, 5000);
    assert(t.st.preset == 4);
    assert(bri("255", 5001) && t.st.preset == 4);

    assert(!wled_tracker_on_status(&t, "junk", 4));
    assert(wled_tracker_on_status(&t, "offline", 7));
    assert(t.st.link == WLED_LINK_STRIP_OFFLINE && !t.st.known && t.st.preset == 0);
    commit(WLED_CMD_PRESET, 2, 6000);
    assert(!t.st.known && t.st.preset == 0); /* no false success */
    assert(bri("50", 6001) && t.st.link == WLED_LINK_ONLINE);
    assert(wled_tracker_on_broker(&t, false) && !t.st.known);
    assert(!wled_tracker_on_broker(&t, false));
}

int main(void)
{
    test_payloads();
    test_preset_bounds();
    test_throttle_drag();
    test_feedback();
    return 0;
}
"""

MODEL_HARNESS = r"""
#include "esp_timer.h"
#include "ha_mqtt.h"
#include "view_event.h"
#include "wled.h"
#include "wled_presets.h"
#include "wled_protocol.h"

#include <assert.h>
#include <stdbool.h>
#include <string.h>

instance_mqtt mqtt_ha_instance;
static view_event_handler_t s_handler;
static struct view_data_wled_state s_state;
static int s_states, s_published, s_subscribed, s_enqueue_err;
static int s_drop_publishes;
static char s_json[64];

struct esp_timer {
    esp_timer_cb_t cb;
    void *arg;
    bool running;
    uint64_t timeout_us;
};
static struct esp_timer s_retry_timer;
static int s_timer_starts;

long long esp_timer_get_time(void) { return 0; }
int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{
    assert(args != NULL && args->callback != NULL && out != NULL);
    s_retry_timer.cb = args->callback;
    s_retry_timer.arg = args->arg;
    s_retry_timer.running = false;
    s_retry_timer.timeout_us = 0;
    *out = &s_retry_timer;
    return ESP_OK;
}
int esp_timer_start_once(esp_timer_handle_t timer, uint64_t timeout_us)
{
    assert(timer == &s_retry_timer);
    if (s_retry_timer.running) return ESP_ERR_INVALID_STATE;
    assert(timeout_us > 0); /* delayed retry, never a busy loop */
    s_retry_timer.running = true;
    s_retry_timer.timeout_us = timeout_us;
    s_timer_starts++;
    return ESP_OK;
}
int esp_timer_stop(esp_timer_handle_t timer)
{
    if (timer != &s_retry_timer || !timer->running) return ESP_ERR_INVALID_STATE;
    timer->running = false;
    return ESP_OK;
}
int esp_timer_delete(esp_timer_handle_t timer)
{
    assert(timer == &s_retry_timer);
    return ESP_OK;
}
static void timer_fire(void)
{
    assert(s_retry_timer.running);
    s_retry_timer.running = false;
    s_retry_timer.cb(s_retry_timer.arg);
}
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *topic, int qos)
{
    (void)c; (void)qos;
    assert(!strcmp(topic, "wled/microduck-c6/g") ||
           !strcmp(topic, "wled/microduck-c6/status"));
    return ++s_subscribed;
}
esp_err_t mqtt_publish_enqueue(
    instance_mqtt *i, const char *topic, const char *data, size_t len)
{
    assert(i == &mqtt_ha_instance);
    assert(strcmp(topic, "wled/microduck/api") == 0);
    if (s_enqueue_err) return s_enqueue_err;
    assert(len < sizeof(s_json));
    memcpy(s_json, data, len);
    s_json[len] = '\0';
    s_published++;
    return ESP_OK;
}
bool view_event_subscribe(enum view_event_id id, view_event_handler_t h, void *c)
{
    (void)c;
    assert(id == VIEW_EVENT_WLED_CMD);
    s_handler = h;
    return true;
}
view_event_delivery_t view_event_publish_state(
    enum view_event_id id, const void *p, size_t size)
{
    assert(id == VIEW_EVENT_WLED_STATE && size == sizeof(s_state));
    if (s_drop_publishes > 0) {
        s_drop_publishes--;
        return VIEW_EVENT_DELIVERY_DROPPED;
    }
    s_state = *(const struct view_data_wled_state *)p;
    s_states++;
    return VIEW_EVENT_DELIVERY_ENQUEUED;
}

static void cmd(uint8_t kind, uint8_t value)
{
    struct view_data_wled_cmd c = {.kind = kind, .value = value};
    s_handler(NULL, VIEW_EVENT_WLED_CMD, &c);
}
static void rx(const char *topic, const char *data)
{
    int n = (int)strlen(data);
    wled_mqtt_on_data(topic, (int)strlen(topic), data, n, 0, n);
}

int main(void)
{
    int client;

    /* Hooks before init are harmless. */
    wled_mqtt_on_connected(&client);
    wled_mqtt_on_disconnected();
    rx(WLED_TOPIC_BRI, "10");
    assert(s_states == 0);
    assert(wled_model_init() == ESP_OK && wled_model_init() == ESP_OK);

    /* Offline: every command is answered once and nothing is queued for later. */
    for (int i = 0; i < 100; i++) {
        cmd(WLED_CMD_PRESET, 4);
        cmd(WLED_CMD_BRIGHTNESS, (uint8_t)i);
        cmd(WLED_CMD_POWER, 1);
    }
    assert(s_published == 0 && s_states == 300);
    assert(s_state.link == WLED_LINK_BROKER_OFFLINE && !s_state.known && !s_state.on);

    wled_mqtt_on_connected(&client);
    assert(s_subscribed == 2 && s_published == 0);
    rx(WLED_TOPIC_STATUS, "online");
    rx(WLED_TOPIC_BRI, "180");
    assert(s_state.link == WLED_LINK_ONLINE && s_state.on && s_state.bri == 180);

    cmd(WLED_CMD_PRESET, 4);
    assert(s_published == 1 && !strcmp(s_json, "{\"ps\":4}") && s_state.preset == 4);
    cmd(WLED_CMD_PRESET, 7);
    assert(s_published == 1 && s_state.preset == 4);
    cmd(WLED_CMD_POWER, 0);
    assert(!strcmp(s_json, "{\"on\":false}") && !s_state.on);

    /* A full MQTT queue leaves the state untouched but still answers. */
    int before = s_states;
    s_enqueue_err = -1;
    cmd(WLED_CMD_POWER, 1);
    assert(s_states == before + 1 && !s_state.on);
    s_enqueue_err = 0;

    /* Other domains' topics, prefixes, and fragments are ignored. */
    before = s_states;
    rx("mdqa/showroom/v1/state", "99");
    rx("wled/microduck-c6/gx", "99");
    rx("wled/microduck-c6/", "99");
    wled_mqtt_on_data(WLED_TOPIC_BRI, (int)strlen(WLED_TOPIC_BRI), "9", 1, 0, 2);
    wled_mqtt_on_data(NULL, 0, "9", 1, 1, 2);
    assert(s_states == before);

    wled_mqtt_on_disconnected();
    assert(s_state.link == WLED_LINK_BROKER_OFFLINE && s_published == 2);

    /* A dropped state is retried with a delayed one-shot timer, not dropped. */
    before = s_states;
    int starts_before = s_timer_starts;
    s_drop_publishes = 1;
    wled_mqtt_on_connected(&client);
    assert(s_states == before && s_state.link == WLED_LINK_BROKER_OFFLINE);
    assert(s_retry_timer.running && s_retry_timer.timeout_us > 0);
    assert(s_timer_starts == starts_before + 1);
    timer_fire();
    assert(s_state.link == WLED_LINK_WAITING && s_states == before + 1);
    assert(!s_retry_timer.running && s_timer_starts == starts_before + 1);

    /* State changes before the retry fires: the retry sends the newest state. */
    wled_mqtt_on_disconnected();
    assert(s_state.link == WLED_LINK_BROKER_OFFLINE);
    before = s_states;
    starts_before = s_timer_starts;
    s_drop_publishes = 3; /* broker connect + status + brightness all busy */
    wled_mqtt_on_connected(&client);
    rx(WLED_TOPIC_STATUS, "online");
    rx(WLED_TOPIC_BRI, "180");
    assert(s_states == before && s_retry_timer.running);
    assert(s_timer_starts == starts_before + 1); /* still one pending timer */
    timer_fire();
    assert(s_states == before + 1);
    assert(s_state.link == WLED_LINK_ONLINE && s_state.known &&
           s_state.on && s_state.bri == 180);
    assert(!s_retry_timer.running);

    /* If the retry itself hits a busy view_event it re-arms, still delayed. */
    wled_mqtt_on_disconnected();
    before = s_states;
    starts_before = s_timer_starts;
    s_drop_publishes = 2; /* connect + first retry */
    wled_mqtt_on_connected(&client);
    assert(s_retry_timer.running && s_timer_starts == starts_before + 1);
    timer_fire();
    assert(s_retry_timer.running && s_timer_starts == starts_before + 2);
    assert(s_states == before);
    timer_fire();
    assert(s_state.link == WLED_LINK_WAITING && s_states == before + 1);
    assert(!s_retry_timer.running);

    /* A delivered publication cancels the pending retry. */
    wled_mqtt_on_disconnected();
    before = s_states;
    starts_before = s_timer_starts;
    s_drop_publishes = 1;
    wled_mqtt_on_connected(&client); /* dropped, timer armed */
    assert(s_retry_timer.running);
    rx(WLED_TOPIC_STATUS, "online"); /* delivered, cancels the timer */
    assert(s_state.link == WLED_LINK_ONLINE && s_states == before + 1);
    assert(!s_retry_timer.running && s_timer_starts == starts_before + 1);
    return 0;
}
"""

MODEL_STUBS = {
    "esp_log.h": """
        #pragma once
        #define ESP_LOGI(tag, ...) ((void)(tag))
        #define ESP_LOGW(tag, ...) ((void)(tag))
    """,
    "esp_timer.h": """
        #pragma once
        #include <stdint.h>
        typedef struct esp_timer *esp_timer_handle_t;
        typedef void (*esp_timer_cb_t)(void *arg);
        typedef struct {
            esp_timer_cb_t callback;
            void *arg;
            const char *name;
        } esp_timer_create_args_t;
        int esp_timer_create(
            const esp_timer_create_args_t *args, esp_timer_handle_t *out);
        int esp_timer_start_once(esp_timer_handle_t timer, uint64_t timeout_us);
        int esp_timer_stop(esp_timer_handle_t timer);
        int esp_timer_delete(esp_timer_handle_t timer);
        long long esp_timer_get_time(void);
    """,
    "freertos/FreeRTOS.h": "#pragma once\n#define portMAX_DELAY 0xffffffffU\n",
    # A non-recursive lock: taking it twice is a deadlock on the device.
    "freertos/semphr.h": """
        #pragma once
        #include <assert.h>
        typedef int *SemaphoreHandle_t;
        static int s_mutex;
        static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_mutex; }
        static inline void xSemaphoreTake(SemaphoreHandle_t m, unsigned t)
        { (void)t; assert(*m == 0); *m = 1; }
        static inline void xSemaphoreGive(SemaphoreHandle_t m) { assert(*m == 1); *m = 0; }
        static inline void vSemaphoreDelete(SemaphoreHandle_t m) { assert(*m == 0); (void)m; }
    """,
    "mqtt_client.h": """
        #pragma once
        typedef void *esp_mqtt_client_handle_t;
        int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *t, int qos);
    """,
    "mqtt.h": """
        #pragma once
        #include <stddef.h>
        typedef int esp_err_t;
        #define ESP_OK 0
        #define ESP_FAIL (-1)
        #define ESP_ERR_NO_MEM 0x101
        #define ESP_ERR_INVALID_STATE 0x103
        typedef struct { int unused; } instance_mqtt;
        esp_err_t mqtt_publish_enqueue(
            instance_mqtt *i, const char *topic, const char *data, size_t len);
    """,
    "ha_mqtt.h": """
        #pragma once
        #include "mqtt.h"
        extern instance_mqtt mqtt_ha_instance;
    """,
}


class WledTests(unittest.TestCase):
    def test_protocol_and_throttle(self) -> None:
        compile_and_run_c_test(
            PROTOCOL_HARNESS,
            sources=[WLED_DIR / "wled_protocol.c"],
            include_dirs=[WLED_DIR, MAIN],
            binary_name="test_wled_protocol",
        )

    def test_model_mqtt_and_offline(self) -> None:
        compile_and_run_c_test(
            MODEL_HARNESS,
            sources=[WLED_DIR / "wled_protocol.c", WLED_DIR / "wled_model.c"],
            include_dirs=[WLED_DIR, MAIN, MAIN / "view_event"],
            stub_headers=MODEL_STUBS,
            binary_name="test_wled_model",
        )

    def test_shared_client_forwards_all_lifecycle_hooks(self) -> None:
        source = (MAIN / "ha" / "ha_mqtt.c").read_text(encoding="utf-8")
        self.assertEqual(source.count("wled_mqtt_on_connected("), 1)
        self.assertEqual(source.count("wled_mqtt_on_data("), 1)
        # Broker-initiated disconnect and deliberate client stop.
        self.assertEqual(source.count("wled_mqtt_on_disconnected("), 2)
        for path in WLED_DIR.glob("*.c"):
            self.assertNotIn(
                "esp_mqtt_client_init", path.read_text(encoding="utf-8"), path.name)

    def test_page_text_is_covered_by_the_cjk_fonts(self) -> None:
        text = (MAIN / "pages" / "page_wled.c").read_text(encoding="utf-8")
        text += (WLED_DIR / "wled_presets.h").read_text(encoding="utf-8")
        text += (MAIN / "i18n" / "i18n_strings.def").read_text(encoding="utf-8")
        needed = {f"U+{ord(ch):04X}" for ch in text if ord(ch) >= 0x80}
        for size in (18, 24):
            font = (MAIN / "assets" / f"ui_font_zh{size}.c").read_text(encoding="utf-8")
            self.assertFalse({cp for cp in needed if f"/* {cp} */" not in font})


if __name__ == "__main__":
    unittest.main(verbosity=2)
