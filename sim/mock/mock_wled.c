#include "mock_wled.h"

#include "view_event.h"
#include "wled_presets.h"
#include "wled_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct wled_tracker s_tracker;

static void publish(void)
{
    (void)view_event_publish_state(
        VIEW_EVENT_WLED_STATE, &s_tracker.st, sizeof(s_tracker.st));
}

static void on_cmd(void *context, enum view_event_id id, const void *payload)
{
    (void)context;
    (void)id;
    char json[WLED_PAYLOAD_MAX];
    if (wled_tracker_format_cmd(&s_tracker, payload, json, sizeof(json)) > 0 &&
        s_tracker.st.link != WLED_LINK_BROKER_OFFLINE) {
        printf("[mock-wled] %s <- %s\n", WLED_TOPIC_API, json);
        wled_tracker_commit_cmd(&s_tracker, payload, 0);
    }
    publish();
}

void mock_wled_start(void)
{
    const char *env = getenv("SIM_WLED_STATE");
    wled_tracker_init(&s_tracker);
    if (env == NULL || strcmp(env, "offline") != 0) {
        const struct view_data_wled_cmd preset = {WLED_CMD_PRESET, 2};
        wled_tracker_on_broker(&s_tracker, true);
        wled_tracker_on_status(&s_tracker, "online", 6);
        wled_tracker_on_brightness(&s_tracker, "180", 3, 0);
        wled_tracker_commit_cmd(&s_tracker, &preset, 0);
    }
    (void)view_event_subscribe(VIEW_EVENT_WLED_CMD, on_cmd, NULL);
    publish();
}
