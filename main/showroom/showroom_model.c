#include "showroom.h"
#include "showroom_photo.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ha_mqtt.h"
#include "mqtt.h"
#include "storage_nvs.h"
#include "view_data_types.h"
#include "view_event.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "showroom-model";

#define SHOWROOM_NVS_PREFIX_KEY "showroom_prefix"
#define SHOWROOM_TOPIC_BUF_SIZE 96
#define SHOWROOM_TICK_PERIOD_US (500ULL * 1000ULL)

static SemaphoreHandle_t s_tracker_lock = NULL;
static struct showroom_tracker s_tracker;
static esp_timer_handle_t s_tick_timer = NULL;
static bool s_initialized = false;

static char s_prefix[SHOWROOM_TOPIC_PREFIX_MAX];
static char s_panel_id[16];
static char s_topic_state[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_result[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_step[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_ack[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_runner_online[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_panel_online[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_cmd[SHOWROOM_TOPIC_BUF_SIZE];
static char s_topic_photo[SHOWROOM_TOPIC_BUF_SIZE];

/* Chunk reassembly buffer for multi-fragment MQTT_EVENT_DATA packets */
static char s_rx_topic[SHOWROOM_TOPIC_BUF_SIZE];
static char s_rx_buf[SHOWROOM_MAX_MSG_BYTES + 1];
static int s_rx_expected_len = 0;
static bool s_rx_active = false;

/* Judged photos have their own reassembly buffer; state stays capped at 2 KiB. */
static struct showroom_photo_rx s_photo_rx;

static uint64_t now_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000LL);
}

static void load_prefix_and_topics(void)
{
    snprintf(s_prefix, sizeof(s_prefix), "%s", SHOWROOM_TOPIC_PREFIX_DEFAULT);

    char nvs_buf[SHOWROOM_TOPIC_PREFIX_MAX];
    memset(nvs_buf, 0, sizeof(nvs_buf));
    size_t nvs_len = sizeof(nvs_buf) - 1;
    if (indicator_nvs_read(SHOWROOM_NVS_PREFIX_KEY, nvs_buf, &nvs_len) == ESP_OK &&
        nvs_len > 0 && nvs_buf[0] != '\0') {
        nvs_buf[nvs_len] = '\0';
        /* Trim trailing '/' if present */
        while (nvs_len > 1 && nvs_buf[nvs_len - 1] == '/') {
            nvs_buf[--nvs_len] = '\0';
        }
        snprintf(s_prefix, sizeof(s_prefix), "%s", nvs_buf);
    }

    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(s_panel_id, sizeof(s_panel_id), "%02x%02x%02x", mac[3], mac[4], mac[5]);
    } else {
        snprintf(s_panel_id, sizeof(s_panel_id), "000000");
    }

    snprintf(s_topic_state, sizeof(s_topic_state), "%s/state", s_prefix);
    snprintf(s_topic_result, sizeof(s_topic_result), "%s/result", s_prefix);
    snprintf(s_topic_step, sizeof(s_topic_step), "%s/step", s_prefix);
    snprintf(s_topic_ack, sizeof(s_topic_ack), "%s/ack", s_prefix);
    snprintf(s_topic_runner_online, sizeof(s_topic_runner_online), "%s/runner/online", s_prefix);
    snprintf(s_topic_panel_online, sizeof(s_topic_panel_online), "%s/panel/%s/online", s_prefix, s_panel_id);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s/cmd", s_prefix);
    snprintf(s_topic_photo, sizeof(s_topic_photo), "%s/photo", s_prefix);

    ESP_LOGI(TAG, "Showroom prefix='%s' panel_id='%s'", s_prefix, s_panel_id);
}

static void publish_current_snapshot_locked(void)
{
    /* Publish straight from the tracker (store copies it under its own lock;
     * lock order tracker -> store). Avoids a several-KB stack copy. */
    showroom_store_publish(&s_tracker.snap);
    xSemaphoreGive(s_tracker_lock);
}

static atomic_bool s_photo_event_pending;

static void publish_photo_state(void)
{
    struct view_data_showroom_photo evt = {
        .revision = showroom_photo_store_revision(),
    };
    view_event_delivery_t delivery = view_event_publish_state(
        VIEW_EVENT_SHOWROOM_PHOTO, &evt, sizeof(evt));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED &&
        delivery != VIEW_EVENT_DELIVERY_COALESCED) {
        atomic_store(&s_photo_event_pending, true); /* repeated by the tick */
    }
}

static void dispatch_complete_message(
    const char *topic, const char *data, size_t data_len)
{
    bool should_publish = false;
    bool photo_changed = false;
    uint64_t ts = now_ms();

    xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
    if (strcmp(topic, s_topic_state) == 0) {
        enum showroom_parse_result r =
            showroom_tracker_on_state(&s_tracker, data, data_len, ts);
        if (r == SHOWROOM_PARSE_OK) {
            should_publish = true;
            if (showroom_photo_store_begin_run(s_tracker.snap.run_id)) {
                photo_changed = true;
            }
        } else if (r == SHOWROOM_PARSE_STALE_SEQ) {
            ESP_LOGD(TAG, "Dropped stale state snapshot");
        } else {
            ESP_LOGW(TAG, "Invalid state JSON (rc=%d, len=%u)", (int)r, (unsigned)data_len);
        }
    } else if (strcmp(topic, s_topic_result) == 0) {
        enum showroom_parse_result r =
            showroom_tracker_on_result(&s_tracker, data, data_len);
        if (r == SHOWROOM_PARSE_OK) {
            should_publish = true;
            /* Only arm the photo store from $P/result if we are in RUNNING,
             * RESULT, or still waiting for the first $P/state snapshot; a
             * retained $P/result arriving in READY/IDLE belongs to an old run. */
            if (!s_tracker.snap.has_state ||
                s_tracker.snap.state == SHOWROOM_STATE_RUNNING ||
                s_tracker.snap.state == SHOWROOM_STATE_RESULT) {
                const char *run_id = s_tracker.snap.result_run_id[0]
                    ? s_tracker.snap.result_run_id : s_tracker.snap.run_id;
                if (showroom_photo_store_begin_run(run_id)) {
                    photo_changed = true;
                }
            }
        } else if (r == SHOWROOM_PARSE_STALE_SEQ) {
            ESP_LOGD(TAG, "Ignored result of another run");
        } else {
            ESP_LOGW(TAG, "Invalid result JSON (rc=%d)", (int)r);
        }
    } else if (strcmp(topic, s_topic_step) == 0) {
        enum showroom_parse_result r =
            showroom_tracker_on_step(&s_tracker, data, data_len);
        if (r == SHOWROOM_PARSE_OK) {
            should_publish = true;
        } else if (r != SHOWROOM_PARSE_STALE_SEQ) {
            ESP_LOGW(TAG, "Invalid step JSON (rc=%d)", (int)r);
        }
    } else if (strcmp(topic, s_topic_ack) == 0) {
        enum showroom_parse_result r =
            showroom_tracker_on_ack(&s_tracker, data, data_len);
        if (r == SHOWROOM_PARSE_OK) {
            should_publish = true;
        }
    } else if (strcmp(topic, s_topic_runner_online) == 0) {
        if (showroom_tracker_on_runner_online(&s_tracker, data, data_len, ts)) {
            should_publish = true;
        }
    }

    if (should_publish) {
        publish_current_snapshot_locked();
    } else {
        xSemaphoreGive(s_tracker_lock);
    }
    if (photo_changed) {
        publish_photo_state();
    }
}

static bool is_showroom_topic(const char *topic, int topic_len)
{
    if (topic == NULL || topic_len <= 0) {
        return false;
    }
    size_t plen = strlen(s_prefix);
    return (size_t)topic_len > plen &&
           memcmp(topic, s_prefix, plen) == 0 &&
           topic[plen] == '/';
}

const char *showroom_mqtt_lwt_topic(void)
{
    return s_initialized ? s_topic_panel_online : NULL;
}

void showroom_mqtt_on_connected(esp_mqtt_client_handle_t client)
{
    if (!s_initialized || client == NULL) {
        return;
    }

    esp_mqtt_client_subscribe(client, s_topic_state, 1);
    esp_mqtt_client_subscribe(client, s_topic_result, 1);
    esp_mqtt_client_subscribe(client, s_topic_step, 1);
    esp_mqtt_client_subscribe(client, s_topic_photo, 1);
    esp_mqtt_client_subscribe(client, s_topic_ack, 1);
    esp_mqtt_client_subscribe(client, s_topic_runner_online, 1);
    esp_mqtt_client_publish(client, s_topic_panel_online, "1", 1, 1, 1);

    xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
    bool changed = showroom_tracker_on_mqtt_connected(&s_tracker, true);
    if (changed) {
        publish_current_snapshot_locked();
    } else {
        xSemaphoreGive(s_tracker_lock);
    }
}

void showroom_mqtt_on_disconnected(void)
{
    if (!s_initialized) {
        return;
    }
    s_rx_active = false;
    showroom_photo_rx_free(&s_photo_rx);
    xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
    bool changed = showroom_tracker_on_mqtt_connected(&s_tracker, false);
    if (changed) {
        publish_current_snapshot_locked();
    } else {
        xSemaphoreGive(s_tracker_lock);
    }
}

static bool is_photo_topic(const char *topic, int topic_len)
{
    size_t plen = strlen(s_topic_photo);
    return topic != NULL && topic_len == (int)plen &&
           memcmp(topic, s_topic_photo, plen) == 0;
}

static void handle_photo_data(
    const char *data, int data_len, int current_offset, int total_len)
{
    if (current_offset < 0 || total_len <= 0) {
        showroom_photo_rx_free(&s_photo_rx);
        return;
    }
    const uint8_t *whole = NULL;
    bool complete = showroom_photo_rx_feed(
        &s_photo_rx,
        (const uint8_t *)data,
        (size_t)data_len,
        (size_t)current_offset,
        (size_t)total_len,
        &whole);
    if (!complete) {
        return;
    }
    bool accepted = showroom_photo_store_accept(whole, (size_t)total_len);
    showroom_photo_rx_free(&s_photo_rx);
    if (accepted) {
        ESP_LOGI(TAG, "Judged photo accepted (%u bytes)", (unsigned)total_len);
        publish_photo_state();
    } else {
        ESP_LOGW(TAG, "Rejected judged photo (%u bytes)", (unsigned)total_len);
    }
}

void showroom_mqtt_on_data(
    const char *topic,
    int topic_len,
    const char *data,
    int data_len,
    int current_offset,
    int total_len)
{
    if (!s_initialized || data == NULL || data_len <= 0 || total_len <= 0) {
        return;
    }

    /*
     * Judged photos use a separate 40 KiB path; state/result stay at 2 KiB.
     * In esp-mqtt, topic is only populated on the first chunk (offset == 0);
     * continuation chunks arrive with topic == NULL, topic_len == 0.
     * Any new message starting at offset 0 abandons an incomplete photo rx.
     */
    if (current_offset == 0) {
        if (is_photo_topic(topic, topic_len)) {
            s_rx_active = false;
            handle_photo_data(data, data_len, current_offset, total_len);
            return;
        }
        if (s_photo_rx.active) {
            showroom_photo_rx_free(&s_photo_rx);
        }
    } else if (s_photo_rx.active || is_photo_topic(topic, topic_len)) {
        if (topic_len > 0 && !is_photo_topic(topic, topic_len)) {
            showroom_photo_rx_free(&s_photo_rx);
        } else {
            handle_photo_data(data, data_len, current_offset, total_len);
            return;
        }
    }

    /* Fast path: complete single-frame message */
    if (current_offset == 0 && data_len == total_len) {
        s_rx_active = false;
        if (!is_showroom_topic(topic, topic_len) ||
            topic_len >= (int)sizeof(s_rx_topic) ||
            total_len > SHOWROOM_MAX_MSG_BYTES) {
            return;
        }
        char topic_buf[SHOWROOM_TOPIC_BUF_SIZE];
        memcpy(topic_buf, topic, (size_t)topic_len);
        topic_buf[topic_len] = '\0';
        dispatch_complete_message(topic_buf, data, (size_t)data_len);
        return;
    }

    /* Chunked reassembly path */
    if (current_offset == 0) {
        s_rx_active = false;
        if (!is_showroom_topic(topic, topic_len) ||
            topic_len >= (int)sizeof(s_rx_topic) ||
            total_len > SHOWROOM_MAX_MSG_BYTES) {
            return;
        }
        memcpy(s_rx_topic, topic, (size_t)topic_len);
        s_rx_topic[topic_len] = '\0';
        s_rx_expected_len = total_len;
        s_rx_active = true;
    }

    if (!s_rx_active || current_offset < 0 ||
        current_offset + data_len > s_rx_expected_len ||
        s_rx_expected_len > SHOWROOM_MAX_MSG_BYTES) {
        s_rx_active = false;
        return;
    }

    memcpy(s_rx_buf + current_offset, data, (size_t)data_len);
    if (current_offset + data_len == s_rx_expected_len) {
        s_rx_buf[s_rx_expected_len] = '\0';
        s_rx_active = false;
        dispatch_complete_message(s_rx_topic, s_rx_buf, (size_t)s_rx_expected_len);
    }
}

static void on_showroom_cmd_event(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    if (id != VIEW_EVENT_SHOWROOM_CMD || event_data == NULL || !s_initialized) {
        return;
    }

    const struct view_data_showroom_cmd *ev =
        (const struct view_data_showroom_cmd *)event_data;
    struct showroom_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (enum showroom_cmd_kind)ev->kind;
    snprintf(cmd.mode, sizeof(cmd.mode), "%s", ev->mode);
    cmd.on = ev->on;

    if (cmd.kind == SHOWROOM_CMD_START) {
        showroom_photo_store_leave_run();
        publish_photo_state();
    }

    char payload[256];
    xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
    int n = showroom_tracker_prepare_cmd(
        &s_tracker, &cmd, now_ms(), payload, sizeof(payload));
    if (n > 0) {
        showroom_store_publish(&s_tracker.snap);
    }
    xSemaphoreGive(s_tracker_lock);

    if (n <= 0) {
        ESP_LOGW(TAG, "Failed to format showroom cmd kind=%u", (unsigned)ev->kind);
        return;
    }

    esp_err_t err = mqtt_publish_enqueue_ex(
        &mqtt_ha_instance, s_topic_cmd, payload, (size_t)n, 1, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to enqueue showroom cmd publish: %d", (int)err);
        xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
        showroom_tracker_cmd_not_sent(&s_tracker);
        publish_current_snapshot_locked();
    } else {
        ESP_LOGI(TAG, "Sent showroom cmd: %s", payload);
    }
}

static void on_tick_timer(void *arg)
{
    (void)arg;
    if (!s_initialized) {
        return;
    }
    xSemaphoreTake(s_tracker_lock, portMAX_DELAY);
    bool changed = showroom_tracker_tick(&s_tracker, now_ms());
    if (changed) {
        publish_current_snapshot_locked();
    } else {
        xSemaphoreGive(s_tracker_lock);
    }
    showroom_store_retry_announce();
    if (atomic_exchange(&s_photo_event_pending, false)) {
        publish_photo_state();
    }
}

int showroom_model_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    showroom_store_init();
    showroom_photo_store_init();
    s_tracker_lock = xSemaphoreCreateMutex();
    if (s_tracker_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    showroom_tracker_init(&s_tracker);
    load_prefix_and_topics();

    const esp_timer_create_args_t timer_args = {
        .callback = on_tick_timer,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "showroom_tick",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(s_tick_timer, SHOWROOM_TICK_PERIOD_US));

    ESP_ERROR_CHECK(view_event_subscribe(
        VIEW_EVENT_SHOWROOM_CMD, on_showroom_cmd_event, NULL) ? ESP_OK : ESP_FAIL);

    s_initialized = true;
    showroom_store_publish(&s_tracker.snap);
    return ESP_OK;
}
