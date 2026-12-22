#ifndef WIFI_CONNECTION_STATE_H
#define WIFI_CONNECTION_STATE_H

#include <stdbool.h>

typedef enum {
    WIFI_CONNECTION_DISCONNECT_IGNORE = 0,
    WIFI_CONNECTION_DISCONNECT_RETRY,
    WIFI_CONNECTION_DISCONNECT_FAIL,
} wifi_connection_disconnect_action_t;

typedef struct {
    bool configured;
    bool reconfiguring;
    bool intentional_disconnect;
    int retry_num;
    int retry_max;
} wifi_connection_state_t;

void wifi_connection_state_init(wifi_connection_state_t *state);
void wifi_connection_state_begin_reconfigure(
    wifi_connection_state_t *state, bool was_active, int retry_max);
void wifi_connection_state_cancel_reconfigure(wifi_connection_state_t *state);
void wifi_connection_state_clear_config(
    wifi_connection_state_t *state, bool was_active);
bool wifi_connection_state_station_started(wifi_connection_state_t *state);
void wifi_connection_state_station_connected(wifi_connection_state_t *state);
wifi_connection_disconnect_action_t wifi_connection_state_disconnected(
    wifi_connection_state_t *state);
bool wifi_connection_state_accept_got_ip(
    wifi_connection_state_t *state, bool associated);

bool wifi_connection_state_is_configured(
    const wifi_connection_state_t *state);
bool wifi_connection_state_is_reconfiguring(
    const wifi_connection_state_t *state);
bool wifi_connection_state_auto_retry_allowed(
    const wifi_connection_state_t *state);

#endif /* WIFI_CONNECTION_STATE_H */
