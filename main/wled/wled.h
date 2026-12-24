#ifndef WLED_H
#define WLED_H

#include "mqtt_client.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize the UI-free LED strip model: turns VIEW_EVENT_WLED_CMD into WLED
 * JSON on the shared MQTT client and publishes VIEW_EVENT_WLED_STATE.
 */
int wled_model_init(void);

/* Hooks invoked by the shared MQTT instance (main/ha/ha_mqtt.c). */
void wled_mqtt_on_connected(esp_mqtt_client_handle_t client);
void wled_mqtt_on_disconnected(void);
void wled_mqtt_on_data(
    const char *topic,
    int topic_len,
    const char *data,
    int data_len,
    int current_offset,
    int total_len);

#ifdef __cplusplus
}
#endif

#endif /* WLED_H */
