/**
 * PC simulator entry point — cross-platform SDL2 (Linux + macOS).
 *
 * Architecture:
 *  - Single thread: lv_timer_handler() and SDL event loop run here.
 *  - lv_port_sem_take/give are no-ops (see lv_port_sim.c).
 *  - Real main/view_event/view_event.c dispatches synchronously via
 *    stubs/view_event_sim_adapter.c.
 *  - Mock data layer publishes state events via view_event_publish_state().
 */
#include "lvgl.h"
#include "lv_port_sim.h"
#include "view_data.h"
#include "view_event.h"

/* View init functions — called directly instead of via indicator_view.c */
#include "i18n/i18n.h"
#include "i18n/i18n_model.h"
#include "nav/nav.h"
#include "display/display_view.h"
#include "ha/ha_config.h"
#include "ha/ha_control_binding.h"
#include "pages/pages.h"
#include "settings/settings_view.h"
#include "wifi/wifi_view.h"

#include "mock/mock_sensors.h"
#include "mock/mock_showroom.h"
#include "showroom/showroom_photo.h"
#include "pages/page_showroom.h"
#include "mock/mock_wled.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void apply_sim_tile_env(void)
{
    const char *sim_tile = getenv("SIM_TILE");
    if (!sim_tile || !*sim_tile) {
        return;
    }

    int tile_count = nav_get_tile_count();
    if (tile_count <= 0) {
        fprintf(stderr,
                "[sim] ignoring SIM_TILE='%s' (no tiles registered)\n",
                sim_tile);
        return;
    }

    char *end = NULL;
    long tile_idx = strtol(sim_tile, &end, 10);
    if (end == sim_tile || *end != '\0' ||
        tile_idx < 0 || tile_idx >= tile_count) {
        fprintf(stderr,
                "[sim] ignoring invalid SIM_TILE='%s' (expected 0..%d)\n",
                sim_tile, tile_count - 1);
        return;
    }

    lv_obj_t *tile = nav_get_tile((int)tile_idx);
    if (!tile) {
        return;
    }
    lv_obj_t *tileview = lv_obj_get_parent(tile);
    lv_obj_update_layout(lv_screen_active());
    lv_tileview_set_tile(tileview, tile, LV_ANIM_OFF);
    printf("[sim] jumped to tile %ld\n", tile_idx);
}

static bool env_enabled(const char *name)
{
    const char *v = getenv(name);
    return v && *v && strcmp(v, "0") != 0;
}

static void inject_synthetic_wifi_list(void)
{
    struct view_data_wifi_list list;
    memset(&list, 0, sizeof(list));
    list.scan_generation = 1;
    list.is_connect = true;
    snprintf(list.connect.ssid, sizeof(list.connect.ssid), "Showroom-Demo-WiFi");
    list.connect.auth_mode = true;
    list.connect.rssi = -52;
    list.cnt = 2;
    snprintf(list.aps[0].ssid, sizeof(list.aps[0].ssid), "Lab-Test-2.4G");
    list.aps[0].auth_mode = true;
    list.aps[0].rssi = -64;
    snprintf(list.aps[1].ssid, sizeof(list.aps[1].ssid), "Visitor-Open");
    list.aps[1].auth_mode = false;
    list.aps[1].rssi = -78;
    (void)view_event_post_command(VIEW_EVENT_WIFI_LIST, &list, sizeof(list));
}

int main(void)
{
    printf("[sim] sensecap-indicator simulator starting\n");

    /* 1. Init LVGL + SDL2 display + input */
    lv_init();
    if (!lv_port_sim_init()) {
        fprintf(stderr, "[sim] failed to initialize SDL2 display\n");
        lv_deinit();
        return 1;
    }

    /* 2. Init view_event before view layer (matches main/main.c boot order) */
    if (!view_event_init()) {
        fprintf(stderr, "[sim] view_event_init failed\n");
        lv_deinit();
        return 1;
    }

    /* Optional initial language from SIM_LANG (zh/en). */
    const char *sim_lang = getenv("SIM_LANG");
    if (sim_lang && *sim_lang) {
        enum app_lang parsed = APP_LANG_ZH;
        if (i18n_parse_code(sim_lang, &parsed)) {
            i18n_model_set_initial(parsed);
            printf("[sim] language set to %s\n", i18n_lang_name(parsed));
        } else {
            fprintf(stderr, "[sim] ignoring invalid SIM_LANG='%s'\n", sim_lang);
        }
    }

    /* 3. Init view layer (hardware-free UI domains) */
    nav_init();
    indicator_display_view_init();
    ha_config_view_init();
    ha_control_binding_init();
    pages_register_all();
    indicator_wifi_view_init();
    settings_view_init();
    i18n_model_init();

    apply_sim_tile_env();

    /* 4. Start mock data injection */
    mock_sensors_start();
    mock_showroom_start();
    mock_wled_start();

    if (env_enabled("SIM_OPEN_SETTINGS")) {
        settings_view_show();
        printf("[sim] opened settings modal\n");
    }
    if (env_enabled("SIM_OPEN_DISPLAY")) {
        uint8_t s = (uint8_t)SCREEN_DISPLAY_MODAL;
        (void)view_event_post_command(VIEW_EVENT_SCREEN_START, &s, sizeof(s));
        printf("[sim] opened display modal\n");
    }
    if (env_enabled("SIM_OPEN_WIFI")) {
        uint8_t s = (uint8_t)SCREEN_WIFI_CONFIG;
        (void)view_event_post_command(VIEW_EVENT_SCREEN_START, &s, sizeof(s));
        inject_synthetic_wifi_list();
        printf("[sim] opened wifi modal\n");
    }
    if (env_enabled("SIM_OPEN_MQTT")) {
        uint8_t s = (uint8_t)SCREEN_BROKER_MODAL;
        (void)view_event_post_command(VIEW_EVENT_SCREEN_START, &s, sizeof(s));
        printf("[sim] opened mqtt modal\n");
    }

    /* SIM_SHOWROOM_ZOOM=<slot> opens a judged photo enlarged, as a tap would. */
    const char *zoom_slot = getenv("SIM_SHOWROOM_ZOOM");
    if (zoom_slot && *zoom_slot) {
        char *end = NULL;
        long idx = strtol(zoom_slot, &end, 10);
        if (end && *end == '\0' && idx >= 0 && idx < SHOWROOM_PHOTO_SLOT_COUNT) {
            showroom_ui_open_zoom(idx);
        }
    }

    /* Optional post-load live switch via VIEW_EVENT_LANG_SET (for verification). */
    const char *switch_lang = getenv("SIM_LANG_SWITCH_AFTER_LOAD");
    if (switch_lang && *switch_lang) {
        enum app_lang target = APP_LANG_ZH;
        if (i18n_parse_code(switch_lang, &target)) {
            uint8_t raw = (uint8_t)target;
            (void)view_event_post_command(VIEW_EVENT_LANG_SET, &raw, sizeof(raw));
            printf("[sim] requested live lang switch -> %s\n", i18n_lang_name(target));
        }
    }

    printf("[sim] entering main loop\n");

    /* 5. Main loop — single thread, no FreeRTOS */
    int rc = lv_port_sim_run();

    lv_deinit();
    printf("[sim] exiting (rc=%d)\n", rc);
    return rc;
}
