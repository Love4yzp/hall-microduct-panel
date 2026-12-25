#include "mock_showroom.h"

#include "showroom_photo.h"
#include "showroom_protocol.h"
#include "showroom_store.h"
#include "sim_test_photos.h"
#include "view_data_types.h"
#include "view_event.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Runs of the light and motion samples that carry judged photos. */
#define SIM_LIGHT_RUN  "20261225-101500-347-light"
#define SIM_MOTION_RUN "20261225-102000-512-motion"

static struct showroom_tracker s_sim_tracker;

#define MODES_JSON(motion_label, motion_ok, motion_msg) \
    "\"modes\":[" \
      "{\"key\":\"light\",\"label\":\"灯光质检\",\"eta_s\":20,\"ok\":true,\"msg\":\"\"}," \
      "{\"key\":\"motion\",\"label\":\"" motion_label "\",\"eta_s\":40,\"ok\":" motion_ok ",\"msg\":\"" motion_msg "\"}" \
    "],"
#define MODES_BOTH_OK MODES_JSON("动作质检", "true", "")

static const char *k_json_ready_partial =
    "{\"v\":1,\"seq\":104,\"boot_id\":\"9f3a61c2\",\"state\":\"READY\","
    MODES_JSON("动作质检 · 不可用", "false", "cam_b(status http=0)")
    "\"error\":null}";

static const char *k_json_motion =
    "{\"v\":1,\"seq\":1843,\"boot_id\":\"9f3a61c2\",\"state\":\"RUNNING\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261223-160000-motion\",\"mode\":\"motion\","
      "\"elapsed_s\":12.0,\"eta_s\":40,"
      "\"stage\":{\"idx\":2,\"total\":3,\"key\":\"stand\",\"label\":\"站立\"},"
      "\"step\":{\"idx\":3,\"total\":5,\"key\":\"visitor_stand\",\"label\":\"让鸭子站起来\","
        "\"cam\":\"B\",\"attempt\":1,\"say\":\"鸭子站起来后先不动\"},"
      "\"counts\":{\"pass\":2,\"fail\":0,\"na\":0,\"error\":0}},"
    "\"error\":null}";

static const char *k_json_motion_timeout =
    "{\"v\":1,\"seq\":1901,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"" SIM_MOTION_RUN "\",\"mode\":\"motion\","
      "\"elapsed_s\":52.0,\"eta_s\":40,"
      "\"counts\":{\"pass\":2,\"fail\":0,\"na\":1,\"error\":0},"
      "\"result\":\"INCOMPLETE\","
      "\"failed\":[{\"key\":\"visitor_stand\",\"label\":\"让鸭子站起来\",\"result\":\"NA\",\"reasons\":[\"VISITOR_TIMEOUT\"]}]},"
    "\"error\":null}";

static const char *k_json_motion_sit_timeout =
    "{\"v\":1,\"seq\":1902,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"" SIM_MOTION_RUN "\",\"mode\":\"motion\","
      "\"elapsed_s\":48.0,\"eta_s\":40,"
      "\"counts\":{\"pass\":3,\"fail\":0,\"na\":1,\"error\":0},"
      "\"result\":\"INCOMPLETE\","
      "\"failed\":[{\"key\":\"visitor_sit\",\"label\":\"让鸭子坐下\",\"result\":\"NA\",\"reasons\":[\"VISITOR_TIMEOUT\"]}]},"
    "\"error\":null}";

static const char *k_json_motion_pass =
    "{\"v\":1,\"seq\":1903,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"" SIM_MOTION_RUN "\",\"mode\":\"motion\","
      "\"elapsed_s\":24.0,\"eta_s\":40,"
      "\"counts\":{\"pass\":5,\"fail\":0,\"na\":0,\"error\":0},"
      "\"result\":\"PASS\",\"failed\":[]},"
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
        "\"duck\":{\"ok\":false,\"msg\":\"robot: no reply in 10s\"},"
        "\"cam_a\":{\"ok\":true,\"msg\":\"1.3.24\"},"
        "\"cam_b\":{\"ok\":false,\"msg\":\"status http=0\"},"
        "\"light\":{\"ok\":true,\"msg\":\"disabled\"}"
      "},"
      "\"battery_v\":7.84"
    "},"
    "\"light\":{\"on\":null},"
    "\"fail_streak\":0,"
    "\"error\":{\"code\":\"PREFLIGHT_FAILED\",\"msg\":\"自检未通过: cam_b(status http=0), duck(robot: no reply in 10s)\"},"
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
        "\"cam_a\":{\"ok\":true,\"msg\":\"1.3.24\"},"
        "\"cam_b\":{\"ok\":true,\"msg\":\"1.3.24\"},"
        "\"light\":{\"ok\":true,\"msg\":\"disabled\"}"
      "},"
      "\"battery_v\":7.92"
    "},"
    "\"light\":{\"on\":null},"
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
      "\"id\":\"20261225-101500-347-light\",\"mode\":\"light\","
      "\"started_at\":\"2026-12-21T15:30:12.004+08:00\","
      "\"elapsed_s\":5.1,\"eta_s\":20,"
      "\"stage\":{\"idx\":2,\"total\":3,\"key\":\"light_on\",\"label\":\"点亮\"},"
      "\"step\":{\"idx\":5,\"total\":7,\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\","
        "\"cam\":\"A\",\"attempt\":1,\"say\":\"相机识别白灯亮没亮\"},"
      "\"counts\":{\"pass\":4,\"fail\":0,\"na\":0,\"error\":0}"
    "},"
    "\"light\":{\"on\":null},"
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
    "\"light\":{\"on\":null},"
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
      "\"id\":\"20261225-101500-347-light\",\"mode\":\"light\","
      "\"started_at\":\"2026-12-21T15:30:12.004+08:00\","
      "\"elapsed_s\":9.8,\"eta_s\":20,"
      "\"counts\":{\"pass\":6,\"fail\":1,\"na\":0,\"error\":0},"
      "\"result\":\"FAIL\","
      "\"failed\":[{\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\",\"result\":\"FAIL\",\"reasons\":[\"NOT_LIT\"]}]"
    "},"
    "\"light\":{\"on\":null},"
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
    "\"error\":{\"code\":\"LOCKED\",\"msg\":\"连续 3 轮设备异常，请联系技术人员\"},"
    "\"dashboard_url\":\"http://192.168.1.10:18765/\""
    "}";

static const char *k_json_step_failed =
    "{\"v\":1,\"run_id\":\"20261225-101500-347-light\",\"idx\":5,\"key\":\"qa_lamp_on\","
    "\"label\":\"识别：白灯亮\",\"stage_key\":\"light_on\",\"result\":\"FAIL\","
    "\"reasons\":[\"NOT_LIT\"],\"confidence\":null,\"attempts\":1,\"files\":{}}";

static const char *k_json_result_pass =
    "{\"v\":1,\"seq\":1910,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261225-101500-347-light\",\"mode\":\"light\",\"elapsed_s\":9.4,\"eta_s\":20,"
      "\"counts\":{\"pass\":7,\"fail\":0,\"na\":0,\"error\":0},"
      "\"result\":\"PASS\",\"failed\":[]},"
    "\"error\":null}";

/* Captured on site */
static const char *k_json_site_problem =
    "{\"v\":1,\"seq\":232,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261225-101500-347-light\",\"mode\":\"light\",\"elapsed_s\":28.6,\"eta_s\":20,"
      "\"counts\":{\"pass\":4,\"fail\":0,\"na\":2,\"error\":0},"
      "\"result\":\"INCOMPLETE\",\"failed\":["
      "{\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\",\"result\":\"NA\",\"reasons\":[\"baseline_scene_changed\"]},"
      "{\"key\":\"qa_lamp_off\",\"label\":\"识别：白灯灭\",\"result\":\"NA\",\"reasons\":[\"baseline_scene_changed\"]}]},"
    "\"error\":null}";

/* Worst-case layout stress test: multiple distinct long failure reasons + photos. */
static const char *k_json_many_reasons =
    "{\"v\":1,\"seq\":1915,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_BOTH_OK
    "\"run\":{\"id\":\"20261225-101500-347-light\",\"mode\":\"light\",\"elapsed_s\":19.2,\"eta_s\":20,"
      "\"counts\":{\"pass\":4,\"fail\":2,\"na\":1,\"error\":0},"
      "\"result\":\"FAIL\",\"failed\":["
      "{\"key\":\"qa_baseline\",\"label\":\"拍全灭底图\",\"result\":\"NA\",\"reasons\":[\"baseline_scene_changed\"]},"
      "{\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\",\"result\":\"FAIL\",\"reasons\":[\"NOT_LIT\"]},"
      "{\"key\":\"qa_lamp_off\",\"label\":\"识别：白灯灭\",\"result\":\"FAIL\",\"reasons\":[\"STUCK_ON\"]}]},"
    "\"error\":null}";

static const char *k_json_device_error =
    "{\"v\":1,\"seq\":1920,\"boot_id\":\"9f3a61c2\",\"state\":\"RESULT\","
    MODES_JSON("动作质检 · 不可用", "false", "cam_b(status http=0)")
    "\"run\":{\"id\":\"20261221-155012-motion\",\"mode\":\"motion\",\"elapsed_s\":12.2,\"eta_s\":40,"
      "\"counts\":{\"pass\":0,\"fail\":0,\"na\":0,\"error\":1},"
      "\"result\":\"INCOMPLETE\","
      "\"failed\":[{\"key\":\"pre_run_health\",\"label\":\"运行前检查\",\"result\":\"ERROR\",\"reasons\":[\"HEALTH_FAILED\"]}]},"
    "\"error\":null}";

/*
 * Feed a judged photo the way $P/photo carries it: one JSON header line, a
 * newline, then the JPEG. Goes through the same store as the firmware, so the
 * run_id must be the current round's or the photo is dropped.
 */
static void feed_light_photo(const char *run_id, const char *key,
                             const unsigned char *jpeg, unsigned int jpeg_len)
{
    uint8_t msg[SHOWROOM_PHOTO_MAX_BYTES];
    int n = snprintf((char *)msg, SHOWROOM_PHOTO_HEADER_MAX_BYTES,
        "{\"v\":1,\"run_id\":\"%s\",\"key\":\"%s\",\"check_id\":\"c\",\"taken_at\":\"t\","
        "\"w\":400,\"h\":225,\"len\":%u,\"lamp\":[172,45],\"roi\":[116,8,179,54],\"focus\":148}\n",
        run_id, key, jpeg_len);
    memcpy(msg + n, jpeg, jpeg_len);
    bool ok = showroom_photo_store_accept(msg, (size_t)n + jpeg_len);
    printf("[mock-showroom] photo %s: %s\n", key, ok ? "accepted" : "rejected");
}

static void feed_motion_photo(const char *run_id, const char *key,
                              const unsigned char *jpeg, unsigned int jpeg_len)
{
    uint8_t msg[SHOWROOM_PHOTO_MAX_BYTES];
    int n = snprintf((char *)msg, SHOWROOM_PHOTO_HEADER_MAX_BYTES,
        "{\"v\":1,\"run_id\":\"%s\",\"key\":\"%s\",\"check_id\":\"c\",\"taken_at\":\"t\","
        "\"w\":400,\"h\":225,\"len\":%u,\"lamp\":null,\"roi\":null,\"focus\":220}\n",
        run_id, key, jpeg_len);
    memcpy(msg + n, jpeg, jpeg_len);
    bool ok = showroom_photo_store_accept(msg, (size_t)n + jpeg_len);
    printf("[mock-showroom] photo %s: %s\n", key, ok ? "accepted" : "rejected");
}

static void feed_both_photos(const char *run_id)
{
    (void)showroom_photo_store_begin_run(run_id);
    feed_light_photo(run_id, SHOWROOM_PHOTO_KEY_ON,
                     sim_photo_lamp_on, sim_photo_lamp_on_len);
    feed_light_photo(run_id, SHOWROOM_PHOTO_KEY_OFF,
                     sim_photo_lamp_off, sim_photo_lamp_off_len);
}

static void feed_both_motion_photos(const char *run_id)
{
    (void)showroom_photo_store_begin_run(run_id);
    feed_motion_photo(run_id, SHOWROOM_PHOTO_KEY_STAND,
                      sim_photo_motion_stand, sim_photo_motion_stand_len);
    feed_motion_photo(run_id, SHOWROOM_PHOTO_KEY_SIT,
                      sim_photo_motion_sit, sim_photo_motion_sit_len);
}

static void apply_sample(const char *name)
{
    showroom_tracker_init(&s_sim_tracker);
    showroom_photo_store_clear();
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
        } else if (strcmp(name, "running_fail") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_running, strlen(k_json_running), 1000);
            showroom_tracker_on_step(&s_sim_tracker, k_json_step_failed, strlen(k_json_step_failed));
        } else if (strcmp(name, "result_pass") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_result_pass, strlen(k_json_result_pass), 1000);
            feed_both_photos(SIM_LIGHT_RUN);
        } else if (strcmp(name, "site_problem") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_site_problem, strlen(k_json_site_problem), 1000);
            feed_both_photos(SIM_LIGHT_RUN);
        } else if (strcmp(name, "result_many_reasons") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_many_reasons, strlen(k_json_many_reasons), 1000);
            feed_both_photos(SIM_LIGHT_RUN);
        } else if (strcmp(name, "device_error") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_device_error, strlen(k_json_device_error), 1000);
        } else if (strcmp(name, "aborting") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_aborting, strlen(k_json_aborting), 1000);
        } else if (strcmp(name, "result") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_result_state, strlen(k_json_result_state), 1000);
        } else if (strcmp(name, "result_photo") == 0) {
            /* A light round with both judged photos received. */
            showroom_tracker_on_state(&s_sim_tracker, k_json_result_state, strlen(k_json_result_state), 1000);
            feed_both_photos(SIM_LIGHT_RUN);
        } else if (strcmp(name, "result_nophoto") == 0) {
            /* The same round, but the photos never arrived. */
            (void)showroom_photo_store_begin_run(SIM_LIGHT_RUN);
            showroom_tracker_on_state(&s_sim_tracker, k_json_result_state, strlen(k_json_result_state), 1000);
        } else if (strcmp(name, "ready_partial") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_ready_partial, strlen(k_json_ready_partial), 1000);
        } else if (strcmp(name, "motion") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion, strlen(k_json_motion), 1000);
        } else if (strcmp(name, "motion_pass") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion_pass, strlen(k_json_motion_pass), 1000);
            feed_both_motion_photos(SIM_MOTION_RUN);
        } else if (strcmp(name, "motion_nophoto") == 0) {
            (void)showroom_photo_store_begin_run(SIM_MOTION_RUN);
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion_pass, strlen(k_json_motion_pass), 1000);
        } else if (strcmp(name, "motion_timeout") == 0) {
            (void)showroom_photo_store_begin_run(SIM_MOTION_RUN);
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion_timeout, strlen(k_json_motion_timeout), 1000);
        } else if (strcmp(name, "motion_sit_timeout") == 0) {
            showroom_tracker_on_state(&s_sim_tracker, k_json_motion_sit_timeout, strlen(k_json_motion_sit_timeout), 1000);
            (void)showroom_photo_store_begin_run(SIM_MOTION_RUN);
            feed_motion_photo(SIM_MOTION_RUN, SHOWROOM_PHOTO_KEY_STAND,
                              sim_photo_motion_stand, sim_photo_motion_stand_len);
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
    showroom_photo_store_init();
    const char *state_env = getenv("SIM_SHOWROOM_STATE");
    const char *sample = (state_env && *state_env) ? state_env : "ready";
    printf("[mock-showroom] loading sample state: %s\n", sample);
    apply_sample(sample);
    (void)view_event_subscribe(VIEW_EVENT_SHOWROOM_CMD, on_sim_cmd, NULL);
}
