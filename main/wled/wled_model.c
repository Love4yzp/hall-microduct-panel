#include "wled.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ha_mqtt.h"
#include "mqtt.h"
#include "view_event.h"
#include "wled_presets.h"
#include "wled_protocol.h"

#include <string.h>

static const char *TAG = "wled-model";

/* view_event_publish_state never waits for its lock; retry a dropped state later. */
#define WLED_STATE_RETRY_DELAY_US (20U * 1000U)

static SemaphoreHandle_t s_lock = NULL;
static esp_timer_handle_t s_state_retry_timer = NULL;
static bool s_state_retry_armed = false;
static struct wled_tracker s_tracker;

static uint64_t now_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000LL);
}

static void schedule_state_retry_locked(void);

/* Called with s_lock held so states reach the queue in the order they happened. */
static void publish_state_locked(void)
{
    view_event_delivery_t delivery = view_event_publish_state(
        VIEW_EVENT_WLED_STATE, &s_tracker.st, sizeof(s_tracker.st));
    if (delivery == VIEW_EVENT_DELIVERY_ENQUEUED ||
        delivery == VIEW_EVENT_DELIVERY_COALESCED) {
        if (s_state_retry_armed) {
            s_state_retry_armed = false;
            (void)esp_timer_stop(s_state_retry_timer);
        }
        return;
    }
    ESP_LOGW(TAG, "state not delivered (%d)", (int)delivery);
    if (delivery == VIEW_EVENT_DELIVERY_DROPPED) {
        /* The retry reads s_tracker.st, so it always publishes the newest state. */
        schedule_state_retry_locked();
    }
}

/* Called with s_lock held. */
static void schedule_state_retry_locked(void)
{
    if (s_state_retry_timer == NULL || s_state_retry_armed) {
        return;
    }
    if (esp_timer_start_once(s_state_retry_timer, WLED_STATE_RETRY_DELAY_US) == ESP_OK) {
        s_state_retry_armed = true;
    } else {
        ESP_LOGW(TAG, "state retry timer not started");
    }
}

static void on_state_retry(void *arg)
{
    (void)arg;
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state_retry_armed = false;
    publish_state_locked();
    xSemaphoreGive(s_lock);
}

static void set_broker_connected(bool connected)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (wled_tracker_on_broker(&s_tracker, connected)) {
        publish_state_locked();
    }
    xSemaphoreGive(s_lock);
}

void wled_mqtt_on_connected(esp_mqtt_client_handle_t client)
{
    if (s_lock == NULL || client == NULL) {
        return;
    }
    /* Leave the offline state first: the retained status can arrive at once. */
    set_broker_connected(true);
    if (esp_mqtt_client_subscribe(client, WLED_TOPIC_STATUS, 0) < 0 ||
        esp_mqtt_client_subscribe(client, WLED_TOPIC_BRI, 0) < 0) {
        ESP_LOGW(TAG, "strip feedback subscription failed");
    }
}

void wled_mqtt_on_disconnected(void)
{
    set_broker_connected(false);
}

static bool topic_is(const char *topic, int topic_len, const char *expected)
{
    size_t len = strlen(expected);
    return topic_len == (int)len && memcmp(topic, expected, len) == 0;
}

void wled_mqtt_on_data(
    const char *topic,
    int topic_len,
    const char *data,
    int data_len,
    int current_offset,
    int total_len)
{
    /* Feedback is a few bytes, so a fragmented message is never ours. */
    if (s_lock == NULL || topic == NULL || data == NULL || data_len <= 0 ||
        current_offset != 0 || data_len != total_len) {
        return;
    }
    bool is_status = topic_is(topic, topic_len, WLED_TOPIC_STATUS);
    if (!is_status && !topic_is(topic, topic_len, WLED_TOPIC_BRI)) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = is_status
        ? wled_tracker_on_status(&s_tracker, data, (size_t)data_len)
        : wled_tracker_on_brightness(&s_tracker, data, (size_t)data_len, now_ms());
    if (changed) {
        ESP_LOGI(TAG, "strip reports %s=%.*s",
                 is_status ? "status" : "bri", data_len, data);
        publish_state_locked();
    }
    xSemaphoreGive(s_lock);
}

static void on_wled_cmd(void *context, enum view_event_id id, const void *payload)
{
    (void)context;
    if (id != VIEW_EVENT_WLED_CMD || payload == NULL) {
        return;
    }
    const struct view_data_wled_cmd *cmd = payload;
    char json[WLED_PAYLOAD_MAX];

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = wled_tracker_format_cmd(&s_tracker, cmd, json, sizeof(json));
    if (n < 0) {
        ESP_LOGW(TAG, "invalid command kind=%u value=%u",
                 (unsigned)cmd->kind, (unsigned)cmd->value);
    } else if (s_tracker.st.link == WLED_LINK_BROKER_OFFLINE) {
        ESP_LOGW(TAG, "MQTT offline, not sent: %s", json);
    } else if (mqtt_publish_enqueue(
                   &mqtt_ha_instance, WLED_TOPIC_API, json, (size_t)n) == ESP_OK) {
        /* QoS 0, not retained: a stale light command must never be replayed. */
        ESP_LOGI(TAG, "%s <- %s", WLED_TOPIC_API, json);
        wled_tracker_commit_cmd(&s_tracker, cmd, now_ms());
    }
    /* Always answer, so a control whose command was not sent snaps back. */
    publish_state_locked();
    xSemaphoreGive(s_lock);
}

int wled_model_init(void)
{
    if (s_lock != NULL) {
        return ESP_OK;
    }
    wled_tracker_init(&s_tracker);
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t timer_args = {
        .callback = on_state_retry,
        .name = "wled_state_retry",
    };
    if (esp_timer_create(&timer_args, &s_state_retry_timer) != ESP_OK) {
        ESP_LOGW(TAG, "state retry timer create failed");
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    if (!view_event_subscribe(VIEW_EVENT_WLED_CMD, on_wled_cmd, NULL)) {
        (void)esp_timer_delete(s_state_retry_timer);
        s_state_retry_timer = NULL;
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_FAIL;
    }
    return ESP_OK;
}
