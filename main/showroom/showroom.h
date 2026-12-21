#ifndef SHOWROOM_H
#define SHOWROOM_H

#include "showroom_protocol.h"
#include "showroom_store.h"

#ifdef ESP_PLATFORM
#include "mqtt_client.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize the showroom domain model (UI-free): loads optional NVS topic
 * prefix override ("showroom_prefix"), derives panel ID from base MAC, starts
 * the 500 ms ack/heartbeat watchdog timer, and subscribes to
 * VIEW_EVENT_SHOWROOM_CMD.
 */
int showroom_model_init(void);

/**
 * Returns the NUL-terminated LWT topic ($P/panel/<id>/online) for attaching to
 * the shared MQTT client config. Returns NULL if not initialized.
 */
const char *showroom_mqtt_lwt_topic(void);

#ifdef ESP_PLATFORM
/**
 * Hooks invoked by the shared MQTT instance (main/ha/ha_mqtt.c) so showroom
 * reuses the single touch-configured MQTT client without creating a second one.
 */
void showroom_mqtt_on_connected(esp_mqtt_client_handle_t client);
void showroom_mqtt_on_disconnected(void);
void showroom_mqtt_on_data(
    const char *topic,
    int topic_len,
    const char *data,
    int data_len,
    int current_offset,
    int total_len);
#endif

#ifdef __cplusplus
}
#endif

#endif /* SHOWROOM_H */
