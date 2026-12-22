#!/usr/bin/env python3
"""Host tests for Wi-Fi reconfiguration and event sequencing."""

from __future__ import annotations

import unittest

from host_test_helper import ROOT, compile_and_run_c_test


HARNESS = r"""
#include <assert.h>
#include <stdbool.h>

#include "wifi_connection_state.h"

int main(void)
{
    wifi_connection_state_t state;
    wifi_connection_state_init(&state);
    assert(!wifi_connection_state_is_configured(&state));
    assert(!wifi_connection_state_auto_retry_allowed(&state));

    /* Switching away from a live AP ignores the intentional disconnect and
     * connects only after the new station-start event. */
    wifi_connection_state_begin_reconfigure(&state, true, 3);
    assert(wifi_connection_state_is_configured(&state));
    assert(!wifi_connection_state_auto_retry_allowed(&state));
    assert(wifi_connection_state_disconnected(&state) ==
           WIFI_CONNECTION_DISCONNECT_IGNORE);
    assert(wifi_connection_state_station_started(&state));
    assert(wifi_connection_state_auto_retry_allowed(&state));

    /* A queued old-IP event cannot win before the new association exists. */
    assert(!wifi_connection_state_accept_got_ip(&state, false));
    wifi_connection_state_station_connected(&state);
    assert(wifi_connection_state_accept_got_ip(&state, true));

    for (int i = 0; i < 3; i++) {
        assert(wifi_connection_state_disconnected(&state) ==
               WIFI_CONNECTION_DISCONNECT_RETRY);
    }
    assert(wifi_connection_state_disconnected(&state) ==
           WIFI_CONNECTION_DISCONNECT_FAIL);

    /* Clearing credentials suppresses every disconnect until reconfiguration. */
    wifi_connection_state_clear_config(&state, true);
    assert(!wifi_connection_state_is_configured(&state));
    assert(wifi_connection_state_disconnected(&state) ==
           WIFI_CONNECTION_DISCONNECT_IGNORE);
    assert(!wifi_connection_state_station_started(&state));

    /* Cancelling a failed background restart keeps the saved config eligible
     * for later automatic recovery. */
    wifi_connection_state_begin_reconfigure(&state, false, 3);
    wifi_connection_state_cancel_reconfigure(&state);
    assert(wifi_connection_state_is_configured(&state));
    assert(wifi_connection_state_auto_retry_allowed(&state));

    return 0;
}
"""


class WifiConnectionStateTests(unittest.TestCase):
    def test_reconfigure_suppresses_old_disconnect_and_stale_ip(self) -> None:
        compile_and_run_c_test(
            HARNESS,
            sources=[ROOT / "main" / "wifi" / "wifi_connection_state.c"],
            include_dirs=[ROOT / "main" / "wifi"],
            timeout=2,
            binary_name="wifi_connection_state_test",
        )

    def test_wifi_model_serializes_reconfigure_and_avoids_runtime_abort(self) -> None:
        source = (ROOT / "main" / "wifi" / "wifi_model.c").read_text(
            encoding="utf-8"
        )
        connect = source.split("static int _wifi_connect", 1)[1]
        connect = connect.split("static void _wifi_cfg_restore", 1)[0]
        self.assertIn("_wifi_control_lock()", connect)
        self.assertIn("wifi_connection_state_begin_reconfigure", connect)
        self.assertIn("esp_wifi_disconnect()", connect)
        self.assertIn("esp_wifi_set_config(WIFI_IF_STA", connect)
        self.assertIn("esp_wifi_start()", connect)
        self.assertNotIn("ESP_ERROR_CHECK", connect)

        disconnect = source.split("case WIFI_EVENT_STA_DISCONNECTED:", 1)[1]
        disconnect = disconnect.split("default:", 1)[0]
        self.assertIn("wifi_connection_state_disconnected", disconnect)
        self.assertIn("WIFI_CONNECTION_DISCONNECT_IGNORE", disconnect)


if __name__ == "__main__":
    unittest.main(verbosity=2)
