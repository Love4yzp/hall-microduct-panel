#include "wifi_connection_state.h"

#include <stddef.h>

void wifi_connection_state_init(wifi_connection_state_t *state)
{
    if (state == NULL) {
        return;
    }
    *state = (wifi_connection_state_t){
        .retry_max = 3,
    };
}

void wifi_connection_state_begin_reconfigure(
    wifi_connection_state_t *state, bool was_active, int retry_max)
{
    if (state == NULL) {
        return;
    }
    *state = (wifi_connection_state_t){
        .configured = true,
        .reconfiguring = true,
        .intentional_disconnect = was_active,
        .retry_num = 0,
        .retry_max = retry_max,
    };
}

void wifi_connection_state_cancel_reconfigure(wifi_connection_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->reconfiguring = false;
    state->intentional_disconnect = false;
}

void wifi_connection_state_clear_config(
    wifi_connection_state_t *state, bool was_active)
{
    if (state == NULL) {
        return;
    }
    *state = (wifi_connection_state_t){
        .intentional_disconnect = was_active,
    };
}

bool wifi_connection_state_station_started(wifi_connection_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    state->reconfiguring = false;
    state->intentional_disconnect = false;
    return state->configured;
}

void wifi_connection_state_station_connected(wifi_connection_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->reconfiguring = false;
    state->intentional_disconnect = false;
}

wifi_connection_disconnect_action_t wifi_connection_state_disconnected(
    wifi_connection_state_t *state)
{
    if (state == NULL) {
        return WIFI_CONNECTION_DISCONNECT_IGNORE;
    }
    if (state->intentional_disconnect) {
        state->intentional_disconnect = false;
        return WIFI_CONNECTION_DISCONNECT_IGNORE;
    }
    if (!state->configured || state->reconfiguring) {
        return WIFI_CONNECTION_DISCONNECT_IGNORE;
    }
    if (state->retry_max < 0 || state->retry_num < state->retry_max) {
        state->retry_num++;
        return WIFI_CONNECTION_DISCONNECT_RETRY;
    }
    return WIFI_CONNECTION_DISCONNECT_FAIL;
}

bool wifi_connection_state_accept_got_ip(
    wifi_connection_state_t *state, bool associated)
{
    if (state == NULL || !associated || !state->configured ||
        state->reconfiguring) {
        return false;
    }
    state->retry_num = 0;
    return true;
}

bool wifi_connection_state_is_configured(
    const wifi_connection_state_t *state)
{
    return state != NULL && state->configured;
}

bool wifi_connection_state_is_reconfiguring(
    const wifi_connection_state_t *state)
{
    return state != NULL && state->reconfiguring;
}

bool wifi_connection_state_auto_retry_allowed(
    const wifi_connection_state_t *state)
{
    return state != NULL && state->configured && !state->reconfiguring;
}
