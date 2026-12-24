#include "mock_showroom.h"

#include "showroom_protocol.h"
#include "showroom_store.h"
#include "view_data_types.h"
#include "view_event.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct showroom_tracker s_sim_tracker;

#define MODES_JSON(motion_label, motion_ok, motion_msg) \
    "\"modes\":[" \
      "{\"key\":\"light\",\"label\":\"灯光质检\",\"eta_s\":10,\"ok\":true,\"msg\":\"\"}," \
      "{\"key\":\"motion\",\"label\":\"" motion_label "\",\"eta_s\":40,\"ok\":" motion_ok ",\"msg\":\"" motion_msg "\"}" \
    "],"
#define MODES_BOTH_OK MODES_JSON("动作质检", "true", "")

static const char *k_json_ready_partial =
    "{\"v\":1,\"seq\":104,\"boot_id\":\"9f3a61c2\",\"state\":\"READY\","
    MODES_JSON("动作质检 · 不可用", "false", "相机B离线")
    "\"error\":null}";

static const char *k_json_motion =
    "{\"v\":1,\"seq\":1843,\"boot_id\":\"9f3a61c2\",\"state\":\"RUNNING\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261223-160000-motion\",\"mode\":\"motion\","
      "\"elapsed_s\":12.0,\"eta_s\":40,"
      "\"stage\":{\"idx\":2,\"total\":3,\"key\":\"stand\",\"label\":\"站立\"},"
      "\"step\":{\"idx\":3,\"total\":5,\"key\":\"visitor_stand\",\"label\":\"请按 A 键：站起来\","
        "\"cam\":\"B\",\"attempt\":1,\"say\":\"请按 A 键，鸭子站起来后先不动，没动时先按 Start 键\"},"
      "\"counts\":{\"pass\":2,\"fail\":0,\"na\":0,\"error\":0}},"
    "\"error\":null}";

static const char *k_json_motion_timeout =
    "{\"v\":1,\"seq\":1901,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261223-160000-motion\",\"mode\":\"motion\","
      "\"elapsed_s\":52.0,\"eta_s\":40,"
      "\"counts\":{\"pass\":2,\"fail\":0,\"na\":1,\"error\":0},"
      "\"result\":\"INCOMPLETE\","
      "\"failed\":[{\"key\":\"visitor_stand\",\"label\":\"请按 A 键：站起来\",\"result\":\"NA\",\"reasons\":[\"VISITOR_TIMEOUT\"]}]},"
    "\"error\":null}";

static const char *k_json_idle =
    "{"
    "\"v\":1,\"seq\":101,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:25:00.000+08:00\","
    "\"state\":\"IDLE\",\"since\":\"2026-12-21T15:24:50.000+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{"
      "\"ok\":false,\"at\":\"2026-12-21T15:24:58.000+08:00\","
      "\"items\":{"
        "\"duck\":{\"ok\":true,\"msg\":\"wifi\"},"
        "\"cam_a\":{\"ok\":true,\"msg\":\"1.3.23\"},"
        "\"cam_b\":{\"ok\":false,\"msg\":\"离线\"},"
        "\"light\":{\"ok\":true,\"msg\":\"\"}"
      "},"
      "\"battery_v\":7.84"
    "},"
    "\"light\":{\"on\":false},"
    "\"fail_streak\":0,"
    "\"error\":{\"code\":\"PREFLIGHT_FAILED\",\"msg\":\"相机B连接超时，请检查网线或供电\"},"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_preflight =
    "{"
    "\"v\":1,\"seq\":102,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:26:00.000+08:00\","
    "\"state\":\"PREFLIGHT\",\"since\":\"2026-12-21T15:25:58.000+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{\"ok\":false,\"at\":null,\"items\":{},\"battery_v\":null},"
    "\"light\":{\"on\":null},"
    "\"fail_streak\":0,\"error\":null,"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_ready =
    "{"
    "\"v\":1,\"seq\":103,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:28:05.000+08:00\","
    "\"state\":\"READY\",\"since\":\"2026-12-21T15:28:01.553+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{"
      "\"ok\":true,\"at\":\"2026-12-21T15:28:01.553+08:00\","
      "\"items\":{"
        "\"duck\":{\"ok\":true,\"msg\":\"wifi\"},"
        "\"cam_a\":{\"ok\":true,\"msg\":\"1.3.23\"},"
        "\"cam_b\":{\"ok\":true,\"msg\":\"1.3.23\"},"
        "\"light\":{\"ok\":true,\"msg\":\"\"}"
      "},"
      "\"battery_v\":7.92"
    "},"
    "\"light\":{\"on\":true},"
    "\"fail_streak\":0,\"error\":null,"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_running =
    "{"
    "\"v\":1,\"seq\":1842,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:30:35.120+08:00\","
    "\"state\":\"RUNNING\",\"since\":\"2026-12-21T15:30:12.004+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{\"ok\":true,\"at\":\"2026-12-21T15:28:01.553+08:00\",\"items\":{},\"battery_v\":7.92},"
    "\"run\":{"
      "\"id\":\"20261221-153012-light\",\"mode\":\"light\","
      "\"started_at\":\"2026-12-21T15:30:12.004+08:00\","
      "\"elapsed_s\":23.1,\"eta_s\":75,"
      "\"stage\":{\"idx\":2,\"total\":4,\"key\":\"led_front\",\"label\":\"正面灯\"},"
      "\"step\":{\"idx\":6,\"total\":21,\"key\":\"qa_front_white\",\"label\":\"闪光灯·白\","
        "\"cam\":\"A\",\"attempt\":1,\"say\":\"RGB 三色混出白光，相机判断亮没亮、颜色对不对\"},"
      "\"counts\":{\"pass\":5,\"fail\":0,\"na\":0,\"error\":0}"
    "},"
    "\"light\":{\"on\":true},"
    "\"fail_streak\":0,\"error\":null,"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_aborting =
    "{"
    "\"v\":1,\"seq\":1850,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:30:43.000+08:00\","
    "\"state\":\"ABORTING\",\"since\":\"2026-12-21T15:30:42.500+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{\"ok\":true,\"at\":\"2026-12-21T15:28:01.553+08:00\",\"items\":{},\"battery_v\":7.90},"
    "\"light\":{\"on\":false},"
    "\"fail_streak\":0,\"error\":null,"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_result_state =
    "{"
    "\"v\":1,\"seq\":1900,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:31:24.000+08:00\","
    "\"state\":\"RESULT\",\"since\":\"2026-12-21T15:31:23.800+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{\"ok\":true,\"at\":\"2026-12-21T15:28:01.553+08:00\",\"items\":{},\"battery_v\":7.88},"
    "\"run\":{"
      "\"id\":\"20261221-153012-light\",\"mode\":\"light\","
      "\"started_at\":\"2026-12-21T15:30:12.004+08:00\","
      "\"elapsed_s\":71.8,\"eta_s\":80,"
      "\"counts\":{\"pass\":19,\"fail\":1,\"na\":0,\"error\":0},"
      "\"result\":\"FAIL\","
      "\"failed\":[{\"key\":\"qa_front_cam\",\"label\":\"摄像头指示灯·红\",\"result\":\"FAIL\",\"reasons\":[\"NOT_LIT\"]}]"
    "},"
    "\"light\":{\"on\":true},"
    "\"fail_streak\":0,\"error\":null,"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_locked =
    "{"
    "\"v\":1,\"seq\":2001,\"boot_id\":\"9f3a61c2\",\"ts\":\"2026-12-21T15:40:00.000+08:00\","
    "\"state\":\"LOCKED\",\"since\":\"2026-12-21T15:39:59.000+08:00\","
    MODES_BOTH_OK
    "\"duck\":{\"sn\":\"MD2611000042\",\"name\":\"Demo Duck\"},"
    "\"preflight\":{\"ok\":false,\"at\":\"2026-12-21T15:39:50.000+08:00\",\"items\":{},\"battery_v\":7.10},"
    "\"light\":{\"on\":null},"
    "\"fail_streak\":3,"
    "\"error\":{\"code\":\"LOCKED\",\"msg\":\"连续 3 轮系统性失败（鸭子 SSH 断开），已自动锁定\"},"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static void apply_sample(const char *name)
{
    showroom_tracker_init(&s_sim_tracker);
    showroom_tracker_on_mqtt_connected(&s_sim_tracker, true);

    if (strcmp(name, "offline") == 0) {
        showroom_tracker_on_runner_online(&s_sim_tracker, "0", 1, 1000);
        showroom_tracker_on_state(&s_sim_tracker, k_json_ready, strlen(k_json_ready), 1000);
    } else {
        showroom_tracker_on_runner_online(&s_sim_tracker, "1", 1, 1000);
        if (strcmp(name, "idle") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_idle, strlen(k_json_idle), 1000);
        } else if (strcmp(name, "preflight") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_preflight, strlen(k_json_preflight), 1000);
        } else if (strcmp(name, "running") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_running, strlen(k_json_running), 1000);
        } else if (strcmp(name, "aborting") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_aborting, strlen(k_json_aborting), 1000);
        } else if (strcmp(name, "result") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_result_state, strlen(k_json_result_state), 1000);
        } else if (strcmp(name, "ready_partial") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_ready_partial, strlen(k_json_ready_partial), 1000);
        } else if (strcmp(name, "motion") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion, strlen(k_json_motion), 1000);
        } else if (strcmp(name, "motion_timeout") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion_timeout, strlen(k_json_motion_timeout), 1000);
        } else if (strcmp(name, "locked") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_locked, strlen(k_json_locked), 1000);
        } else {
            showroom_tracker_on_state(&s_sim_tracker, k_json_ready, strlen(k_json_ready), 1000);
        }
    }
    showroom_store_publish(&s_sim_tracker.snap);
}

static void on_sim_cmd(
    void *handler_args, enum view_event_id id, const void *event_data)
{
    (void)handler_args;
    if (id != VIEW_EVENT_SHOWROOM_CMD || event_data == NULL) {
        return;
    }
    const struct view_data_showroom_cmd *ev =
        (const struct view_data_showroom_cmd *)event_data;
    struct showroom_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (enum showroom_cmd_kind)ev->kind;
    snprintf(cmd.mode, sizeof(cmd.mode), "%s", ev->mode);
    cmd.on = ev->on;

    char json[256];
    int n = showroom_tracker_prepare_cmd(&s_sim_tracker, &cmd, 2000, json, sizeof(json));
    if (n > 0) {
        printf("[mock-showroom] cmd -> %s\n", json);
    }

    /* Interactive demo transitions in desktop simulator */
    switch (cmd.kind) {
        case SHOWROOM_CMD_PREFLIGHT:
            apply_sample("preflight");
            break;
        case SHOWROOM_CMD_START:
            apply_sample(strcmp(cmd.mode, "motion") == 0 ? "motion" : "running");
            break;
        case SHOWROOM_CMD_ABORT:
            apply_sample("aborting");
            break;
        case SHOWROOM_CMD_RESET:
            apply_sample("ready");
            break;
        case SHOWROOM_CMD_UNLOCK:
            apply_sample("idle");
            break;
        case SHOWROOM_CMD_LIGHT:
            s_sim_tracker.snap.light_state = cmd.on ? SHOWROOM_LIGHT_ON : SHOWROOM_LIGHT_OFF;
            showroom_store_publish(&s_sim_tracker.snap);
            break;
        default:
            break;
    }
}

void mock_showroom_start(void)
{
    showroom_store_init();
    const char *state_env = getenv("SIM_SHOWROOM_STATE");
    const char *sample = (state_env && *state_env) ? state_env : "ready";
    printf("[mock-showroom] loading sample state: %s\n", sample);
    apply_sample(sample);
    (void)view_event_subscribe(VIEW_EVENT_SHOWROOM_CMD, on_sim_cmd, NULL);
}
