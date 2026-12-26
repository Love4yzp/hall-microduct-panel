#!/usr/bin/env python3
"""Host-side unit tests for main/showroom/showroom_protocol.c."""

from __future__ import annotations

import unittest
from pathlib import Path

from host_test_helper import compile_and_run_c_test


ROOT = Path(__file__).resolve().parent.parent
SHOWROOM_DIR = ROOT / "main" / "showroom"
PAGES_DIR = ROOT / "main" / "pages"
I18N_DIR = ROOT / "main" / "i18n"


HARNESS_C = r"""
#include "showroom_protocol.h"
#include "page_showroom_text.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_parse_running_example(void)
{
    const char *json =
        "{"
        "\"v\": 1, \"seq\": 1842, \"boot_id\": \"9f3a61c2\", \"ts\": \"2026-12-21T15:30:35.120+08:00\","
        "\"state\": \"RUNNING\", \"since\": \"2026-12-21T15:30:12.004+08:00\","
        "\"modes\": ["
          "{\"key\": \"quick\", \"label\": \"快速演示\", \"eta_s\": 75},"
          "{\"key\": \"full\",  \"label\": \"完整质检\", \"eta_s\": 180},"
          "{\"key\": \"fault\", \"label\": \"故障演示\", \"eta_s\": 75}"
        "],"
        "\"duck\": {\"sn\": \"MD2611000042\", \"name\": \"Demo Duck\"},"
        "\"preflight\": {"
          "\"ok\": true, \"at\": \"2026-12-21T15:28:01.553+08:00\","
          "\"items\": {"
            "\"duck\": {\"ok\": true, \"msg\": \"\"},"
            "\"script\": {\"ok\": true, \"msg\": \"\"},"
            "\"cam_a\": {\"ok\": true, \"msg\": \"1.3.23\"},"
            "\"cam_b\": {\"ok\": true, \"msg\": \"1.3.23\"},"
            "\"light\": {\"ok\": true, \"msg\": \"\"}"
          "},"
          "\"battery_v\": 7.92"
        "},"
        "\"run\": {"
          "\"id\": \"20261221-153012-quick\", \"mode\": \"quick\","
          "\"started_at\": \"2026-12-21T15:30:12.004+08:00\","
          "\"elapsed_s\": 23.1, \"eta_s\": 75,"
          "\"stage\": {\"idx\": 2, \"total\": 5, \"key\": \"led_front\", \"label\": \"正面灯\"},"
          "\"step\": {\"idx\": 6, \"total\": 21, \"key\": \"qa_front_white\", \"label\": \"闪光灯·白\","
            "\"cam\": \"A\", \"attempt\": 1, \"say\": \"相机先拍一张全灭底图，再逐颗点亮比对颜色\"},"
          "\"counts\": {\"pass\": 5, \"fail\": 0, \"na\": 0, \"error\": 0}"
        "},"
        "\"light\": {\"on\": true},"
        "\"fail_streak\": 0, \"error\": null,"
        "\"dashboard_url\": \"http://192.168.1.10:18765/\","
        "\"unknown_extra\": {\"nested\": [1, true, null, \"ignored\"]}"
        "}";

    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    assert(showroom_parse_state_json(json, strlen(json), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.has_state);
    assert(snap.seq == 1842);
    assert(strcmp(snap.boot_id, "9f3a61c2") == 0);
    assert(snap.light_state == SHOWROOM_LIGHT_ON);
    assert(snap.state == SHOWROOM_STATE_RUNNING);
    assert(snap.mode_count == 3);
    assert(strcmp(snap.modes[0].key, "quick") == 0);
    assert(strcmp(snap.modes[0].label, "快速演示") == 0);
    assert(snap.modes[0].eta_s == 75);
    assert(strcmp(snap.duck_sn, "MD2611000042") == 0);
    assert(snap.preflight_ok);
    assert(snap.has_battery_v && fabsf(snap.battery_v - 7.92f) < 0.01f);
    assert(snap.pf_cam_a.present && snap.pf_cam_a.ok && strcmp(snap.pf_cam_a.msg, "1.3.23") == 0);
    assert(snap.has_run);
    assert(snap.stage_idx == 2 && snap.stage_total == 5);
    assert(strcmp(snap.stage_key, "led_front") == 0);
    assert(strcmp(snap.stage_label, "正面灯") == 0);
    assert(snap.step_idx == 6 && snap.step_total == 21);
    assert(strcmp(snap.step_label, "闪光灯·白") == 0);
    assert(strcmp(snap.step_cam, "A") == 0);
    assert(strcmp(snap.step_say, "相机先拍一张全灭底图，再逐颗点亮比对颜色") == 0);
    assert(snap.count_pass == 5);
    assert(!snap.has_error);
    assert(strcmp(snap.dashboard_url, "http://192.168.1.10:18765/") == 0);
}

static void test_boot_id_and_stale_seq(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    showroom_tracker_on_runner_online(&t, "1", 1, 100);

    const char *s10 = "{\"v\":1,\"seq\":10,\"boot_id\":\"aaaa1111\",\"state\":\"READY\",\"modes\":[],\"preflight\":{\"ok\":true,\"items\":{},\"battery_v\":null},\"light\":{\"on\":true},\"fail_streak\":0,\"error\":null}";
    const char *s9  = "{\"v\":1,\"seq\":9,\"boot_id\":\"aaaa1111\",\"state\":\"IDLE\",\"modes\":[],\"preflight\":{\"ok\":false,\"items\":{},\"battery_v\":null},\"light\":{\"on\":false},\"fail_streak\":0,\"error\":null}";
    const char *s2_new_boot = "{\"v\":1,\"seq\":2,\"boot_id\":\"bbbb2222\",\"state\":\"IDLE\",\"modes\":[],\"preflight\":{\"ok\":false,\"items\":{},\"battery_v\":null},\"light\":{\"on\":null},\"fail_streak\":0,\"error\":null}";
    const char *s1_new_boot = "{\"v\":1,\"seq\":1,\"boot_id\":\"bbbb2222\",\"state\":\"READY\",\"modes\":[],\"preflight\":{\"ok\":true,\"items\":{},\"battery_v\":null},\"light\":{\"on\":true},\"fail_streak\":0,\"error\":null}";

    assert(showroom_tracker_on_state(&t, s10, strlen(s10), 100) == SHOWROOM_PARSE_OK);
    assert(t.snap.state == SHOWROOM_STATE_READY);
    assert(t.snap.seq == 10);
    assert(strcmp(t.snap.boot_id, "aaaa1111") == 0);
    assert(t.snap.light_state == SHOWROOM_LIGHT_ON);

    /* Same boot_id + older seq must be discarded */
    assert(showroom_tracker_on_state(&t, s9, strlen(s9), 200) == SHOWROOM_PARSE_STALE_SEQ);
    assert(t.snap.state == SHOWROOM_STATE_READY);
    assert(t.snap.seq == 10);

    /* New boot_id accepts smaller seq directly and resets baseline */
    assert(showroom_tracker_on_state(&t, s2_new_boot, strlen(s2_new_boot), 300) == SHOWROOM_PARSE_OK);
    assert(t.snap.state == SHOWROOM_STATE_IDLE);
    assert(t.snap.seq == 2);
    assert(strcmp(t.snap.boot_id, "bbbb2222") == 0);
    assert(t.snap.light_state == SHOWROOM_LIGHT_UNKNOWN);

    /* Older seq under the new boot_id is discarded */
    assert(showroom_tracker_on_state(&t, s1_new_boot, strlen(s1_new_boot), 350) == SHOWROOM_PARSE_STALE_SEQ);
    assert(t.snap.seq == 2);
}

static void test_truncated_state_only_advances_seq(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    showroom_tracker_on_runner_online(&t, "1", 1, 100);

    const char *s5 = "{\"v\":1,\"seq\":5,\"boot_id\":\"aaaa1111\",\"state\":\"READY\",\"modes\":[],\"preflight\":{\"ok\":true,\"items\":{},\"battery_v\":null},\"light\":{\"on\":true},\"fail_streak\":0,\"error\":null}";
    const char *t6 = "{\"v\":1,\"seq\":6,\"boot_id\":\"aaaa1111\",\"state\":\"RUNNING\",\"truncated\":true}";
    const char *s5_again = "{\"v\":1,\"seq\":5,\"boot_id\":\"aaaa1111\",\"state\":\"IDLE\",\"modes\":[],\"preflight\":{\"ok\":false,\"items\":{},\"battery_v\":null},\"light\":{\"on\":false},\"fail_streak\":0,\"error\":null}";

    assert(showroom_tracker_on_state(&t, s5, strlen(s5), 100) == SHOWROOM_PARSE_OK);
    assert(showroom_tracker_on_state(&t, t6, strlen(t6), 200) == SHOWROOM_PARSE_OK);
    /* screen data untouched, seq baseline advanced */
    assert(t.snap.state == SHOWROOM_STATE_READY);
    assert(t.snap.light_state == SHOWROOM_LIGHT_ON);
    assert(t.snap.seq == 6);
    assert(showroom_tracker_on_state(&t, s5_again, strlen(s5_again), 300) == SHOWROOM_PARSE_STALE_SEQ);
}

static void test_light_states_and_no_local_prediction(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    showroom_tracker_on_runner_online(&t, "1", 1, 100);

    const char *s_null  = "{\"v\":1,\"seq\":1,\"boot_id\":\"c1c1c1c1\",\"state\":\"READY\",\"light\":{\"on\":null}}";
    const char *s_false = "{\"v\":1,\"seq\":2,\"boot_id\":\"c1c1c1c1\",\"state\":\"READY\",\"light\":{\"on\":false}}";
    const char *s_true  = "{\"v\":1,\"seq\":3,\"boot_id\":\"c1c1c1c1\",\"state\":\"READY\",\"light\":{\"on\":true}}";

    assert(showroom_tracker_on_state(&t, s_null, strlen(s_null), 100) == SHOWROOM_PARSE_OK);
    assert(t.snap.light_state == SHOWROOM_LIGHT_UNKNOWN);

    assert(showroom_tracker_on_state(&t, s_false, strlen(s_false), 200) == SHOWROOM_PARSE_OK);
    assert(t.snap.light_state == SHOWROOM_LIGHT_OFF);

    /* Sending light command must NOT predict/mutate snap.light_state locally */
    struct showroom_cmd cmd = { .kind = SHOWROOM_CMD_LIGHT, .on = true };
    char buf[256];
    assert(showroom_tracker_prepare_cmd(&t, &cmd, 250, buf, sizeof(buf)) > 0);
    assert(t.snap.light_state == SHOWROOM_LIGHT_OFF);

    assert(showroom_tracker_on_state(&t, s_true, strlen(s_true), 300) == SHOWROOM_PARSE_OK);
    assert(t.snap.light_state == SHOWROOM_LIGHT_ON);
}

static void test_state_result_with_embedded_failed(void)
{
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);

    const char *state_res =
        "{"
        "\"v\":1,\"seq\":50,\"boot_id\":\"d2d2d2d2\",\"state\":\"RESULT\","
        "\"run\":{"
          "\"id\":\"20261221-153012-fault\",\"mode\":\"fault\","
          "\"elapsed_s\":71.8,\"eta_s\":80,"
          "\"counts\":{\"pass\":19,\"fail\":1,\"na\":0,\"error\":0},"
          "\"result\":\"FAIL\","
          "\"failed\":[{\"key\":\"qa_front_cam\",\"label\":\"摄像头指示灯·红\",\"result\":\"FAIL\",\"reasons\":[\"NOT_LIT\"]}]"
        "},"
        "\"light\":{\"on\":true}"
        "}";

    assert(showroom_parse_state_json(state_res, strlen(state_res), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.state == SHOWROOM_STATE_RESULT);
    assert(snap.has_result);
    assert(snap.result_kind == SHOWROOM_RESULT_FAIL);
    assert(strcmp(snap.result_mode, "fault") == 0);
    assert(snap.failed_count == 1);
    assert(strcmp(snap.failed[0].label, "摄像头指示灯·红") == 0);
    assert(strcmp(snap.failed[0].reason, "NOT_LIT") == 0);
}

static void test_ack_timeout_and_heartbeat_timeout(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    showroom_tracker_on_runner_online(&t, "1", 1, 1000);

    /* Command formatting & 3s ack timeout */
    struct showroom_cmd cmd = { .kind = SHOWROOM_CMD_START, .mode = "quick", .on = false };
    char buf[256];
    int n = showroom_tracker_prepare_cmd(&t, &cmd, 1000, buf, sizeof(buf));
    assert(n > 0);
    assert(strstr(buf, "\"id\":\"p-000001\"") != NULL);
    assert(strstr(buf, "\"cmd\":\"start\"") != NULL);
    assert(strstr(buf, "\"mode\":\"quick\"") != NULL);
    assert(strstr(buf, "\"from\":\"panel\"") != NULL);

    /* At 3999ms (<3000ms elapsed): not timed out yet */
    assert(!showroom_tracker_tick(&t, 3999));
    assert(!t.snap.cmd_timeout);

    /* At 4000ms (3000ms elapsed): triggers "控制器未响应" */
    assert(showroom_tracker_tick(&t, 4000));
    assert(t.snap.cmd_timeout);
    assert(strcmp(t.snap.notice_msg, "控制器未响应") == 0);

    /* Second command receives BUSY ack */
    struct showroom_cmd cmd2 = { .kind = SHOWROOM_CMD_LIGHT, .on = true };
    n = showroom_tracker_prepare_cmd(&t, &cmd2, 5000, buf, sizeof(buf));
    assert(n > 0);
    assert(strstr(buf, "\"id\":\"p-000002\"") != NULL);
    assert(strstr(buf, "\"on\":true") != NULL);

    const char *ack_busy = "{\"v\":1,\"id\":\"p-000002\",\"ok\":false,\"code\":\"BUSY\",\"state\":\"READY\",\"msg\":\"busy\"}";
    assert(showroom_tracker_on_ack(&t, ack_busy, strlen(ack_busy)) == SHOWROOM_PARSE_OK);
    assert(!t.pending_ack);
    assert(strstr(t.snap.notice_msg, "忙碌") != NULL);

    /* REJECTED_STATE is silently ignored */
    struct showroom_cmd cmd3 = { .kind = SHOWROOM_CMD_ABORT };
    n = showroom_tracker_prepare_cmd(&t, &cmd3, 6000, buf, sizeof(buf));
    assert(n > 0);
    const char *ack_rej = "{\"v\":1,\"id\":\"p-000003\",\"ok\":false,\"code\":\"REJECTED_STATE\",\"state\":\"READY\",\"msg\":\"nope\"}";
    assert(showroom_tracker_on_ack(&t, ack_rej, strlen(ack_rej)) == SHOWROOM_PARSE_OK);
    assert(t.snap.notice_msg[0] == '\0');

    /* RUNNING 5s heartbeat timeout */
    const char *s_run = "{\"v\":1,\"seq\":20,\"state\":\"RUNNING\",\"run\":{\"id\":\"r1\",\"mode\":\"quick\",\"elapsed_s\":1.0,\"eta_s\":75,\"counts\":{\"pass\":1,\"fail\":0,\"na\":0,\"error\":0}}}";
    assert(showroom_tracker_on_state(&t, s_run, strlen(s_run), 10000) == SHOWROOM_PARSE_OK);
    assert(!t.snap.offline_overlay);
    assert(!showroom_tracker_tick(&t, 15000));
    assert(!t.snap.offline_overlay);
    assert(showroom_tracker_tick(&t, 15001));
    assert(t.snap.offline_overlay);
}

static void test_result_and_truncation_safety(void)
{
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);

    const char *res_json =
        "{"
        "\"v\": 1, \"run_id\": \"20261221-153012-fault\", \"mode\": \"fault\","
        "\"result\": \"FAIL\", \"duration_s\": 71.8,"
        "\"counts\": {\"pass\": 19, \"fail\": 1, \"na\": 0, \"error\": 0},"
        "\"failed\": [{\"key\": \"qa_front_cam\", \"label\": \"摄像头指示灯·红\", \"result\": \"FAIL\", \"reasons\": [\"NOT_LIT\"]}],"
        "\"aborted_by\": null"
        "}";
    assert(showroom_parse_result_json(res_json, strlen(res_json), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.has_result);
    assert(snap.result_kind == SHOWROOM_RESULT_FAIL);
    assert(snap.failed_count == 1);
    assert(strcmp(snap.failed[0].label, "摄像头指示灯·红") == 0);
    assert(strcmp(snap.failed[0].reason, "NOT_LIT") == 0);

    /* Reject > 2 KiB message */
    char big[SHOWROOM_MAX_MSG_BYTES + 32];
    memset(big, ' ', sizeof(big));
    big[0] = '{';
    big[sizeof(big) - 2] = '}';
    big[sizeof(big) - 1] = '\0';
    assert(showroom_parse_state_json(big, sizeof(big) - 1, &snap) == SHOWROOM_PARSE_TOO_LARGE);

    /* UTF-8 safe truncation on long Chinese error.msg */
    char long_zh[512];
    strcpy(long_zh, "{\"v\":1,\"seq\":99,\"state\":\"LOCKED\",\"error\":{\"code\":\"LOCKED\",\"msg\":\"");
    for (int i = 0; i < 60; i++) {
        strcat(long_zh, "故障");
    }
    strcat(long_zh, "\"}}");
    assert(showroom_parse_state_json(long_zh, strlen(long_zh), &snap) == SHOWROOM_PARSE_OK);
    size_t mlen = strlen(snap.error_msg);
    assert(mlen > 0 && mlen < sizeof(snap.error_msg));
    /* Every Chinese char in "故障" is 3 UTF-8 bytes, so truncated length must be a multiple of 3! */
    assert(mlen % 3 == 0);
}

static void test_mode_availability(void)
{
    const char *json =
        "{\"v\":1,\"seq\":1,\"boot_id\":\"b\",\"state\":\"READY\",\"modes\":["
        "{\"key\":\"light\",\"label\":\"灯光质检\",\"eta_s\":10,\"ok\":true,\"msg\":\"\"},"
        "{\"key\":\"motion\",\"label\":\"动作质检 · 不可用\",\"eta_s\":40,\"ok\":false,\"msg\":\"相机B离线\"},"
        "{\"key\":\"old\",\"label\":\"旧\"}]}";
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    assert(showroom_parse_state_json(json, strlen(json), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.mode_count == 3);
    assert(snap.modes[0].ok && snap.modes[0].msg[0] == '\0');
    assert(!snap.modes[1].ok && strcmp(snap.modes[1].msg, "相机B离线") == 0);
    assert(snap.modes[2].ok); /* runners without the field stay usable */
}

static void test_preflight_missing_keys_are_absent(void)
{
    const char *json =
        "{\"v\":1,\"seq\":10,\"boot_id\":\"b\",\"state\":\"IDLE\","
        "\"modes\":[{\"key\":\"light\",\"label\":\"灯光质检\",\"eta_s\":10,\"ok\":true,\"msg\":\"\"}],"
        "\"preflight\":{\"ok\":false,\"at\":\"2026-12-23T10:00:00+08:00\",\"items\":{"
          "\"duck\":{\"ok\":true,\"msg\":\"wifi\"},"
          "\"cam_a\":{\"ok\":true,\"msg\":\"1.3.23\"},"
          "\"light\":{\"ok\":false,\"msg\":\"离线\"}},"
          "\"battery_v\":null}}";
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    assert(showroom_parse_state_json(json, strlen(json), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.pf_duck.present && snap.pf_duck.ok &&
           strcmp(snap.pf_duck.msg, "wifi") == 0);
    assert(snap.pf_cam_a.present && snap.pf_cam_a.ok);
    assert(snap.pf_light.present && !snap.pf_light.ok &&
           strcmp(snap.pf_light.msg, "离线") == 0);
    /* Keys the runner does not mention are not applicable. */
    assert(!snap.pf_script.present);
    assert(!snap.pf_cam_b.present);
    assert(!snap.has_battery_v);
}

static void test_incomplete_motion_result(void)
{
    const char *json =
        "{\"v\":1,\"seq\":1901,\"boot_id\":\"b\",\"state\":\"RESULT\","
        "\"modes\":["
          "{\"key\":\"light\",\"label\":\"灯光质检\",\"eta_s\":10,\"ok\":true,\"msg\":\"\"},"
          "{\"key\":\"motion\",\"label\":\"动作质检\",\"eta_s\":40,\"ok\":false,\"msg\":\"相机B离线\"}"
        "],"
        "\"run\":{\"id\":\"20261223-160000-motion\",\"mode\":\"motion\","
          "\"elapsed_s\":52.0,\"eta_s\":40,"
          "\"counts\":{\"pass\":2,\"fail\":0,\"na\":1,\"error\":0},"
          "\"result\":\"INCOMPLETE\","
          "\"failed\":[{\"key\":\"visitor_stand\",\"label\":\"请按 A 键：站起来\","
            "\"result\":\"NA\",\"reasons\":[\"VISITOR_TIMEOUT\",\"DUCK_NOT_VISIBLE\"]}]}}";
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    assert(showroom_parse_state_json(json, strlen(json), &snap) == SHOWROOM_PARSE_OK);
    assert(snap.state == SHOWROOM_STATE_RESULT);
    assert(snap.has_result && snap.result_kind == SHOWROOM_RESULT_INCOMPLETE);
    assert(strcmp(snap.result_mode, "motion") == 0);
    assert(snap.count_pass == 2 && snap.count_na == 1);
    assert(snap.failed_count == 1);
    assert(strcmp(snap.failed[0].result, "NA") == 0);
    assert(strcmp(snap.failed[0].reason, "VISITOR_TIMEOUT") == 0);
    assert(!snap.modes[1].ok);
}

static void test_failed_step_shows_while_running(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    const char *run = "{\"v\":1,\"seq\":%d,\"boot_id\":\"b\",\"state\":\"RUNNING\",\"run\":{\"id\":\"%s\",\"mode\":\"light\",\"counts\":{\"pass\":4,\"fail\":0,\"na\":0,\"error\":0}}}";
    char buf[512];
    snprintf(buf, sizeof(buf), run, 1, "r1");
    assert(showroom_tracker_on_state(&t, buf, strlen(buf), 100) == SHOWROOM_PARSE_OK);

    const char *pass = "{\"v\":1,\"run_id\":\"r1\",\"key\":\"lamp_on\",\"label\":\"点亮\",\"result\":\"PASS\",\"reasons\":[],\"files\":{}}";
    const char *skipped = "{\"v\":1,\"run_id\":\"r1\",\"key\":\"duck_sit\",\"label\":\"坐下\",\"result\":\"SKIPPED\",\"reasons\":[\"POSTURE_UNKNOWN\"]}";
    const char *fail = "{\"v\":1,\"run_id\":\"r1\",\"idx\":5,\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\",\"result\":\"FAIL\",\"reasons\":[\"NOT_LIT\",\"X\"],\"confidence\":null,\"files\":{\"annotated\":\"u\"}}";
    const char *other = "{\"v\":1,\"run_id\":\"r0\",\"key\":\"k\",\"label\":\"l\",\"result\":\"FAIL\",\"reasons\":[]}";
    assert(showroom_tracker_on_step(&t, pass, strlen(pass)) == SHOWROOM_PARSE_STALE_SEQ);
    assert(showroom_tracker_on_step(&t, skipped, strlen(skipped)) == SHOWROOM_PARSE_STALE_SEQ);
    assert(showroom_tracker_on_step(&t, other, strlen(other)) == SHOWROOM_PARSE_STALE_SEQ);
    assert(showroom_tracker_on_step(&t, "{\"v\":1", 6) == SHOWROOM_PARSE_INVALID);
    assert(t.snap.failed_count == 0);
    assert(showroom_tracker_on_step(&t, fail, strlen(fail)) == SHOWROOM_PARSE_OK);
    /* QoS 1 may deliver twice */
    assert(showroom_tracker_on_step(&t, fail, strlen(fail)) == SHOWROOM_PARSE_STALE_SEQ);
    assert(t.snap.failed_count == 1);
    assert(strcmp(t.snap.failed[0].reason, "NOT_LIT") == 0);

    /* Survives the 1 s heartbeats of this run, not the start of the next one */
    snprintf(buf, sizeof(buf), run, 2, "r1");
    assert(showroom_tracker_on_state(&t, buf, strlen(buf), 200) == SHOWROOM_PARSE_OK);
    assert(t.snap.failed_count == 1);
    snprintf(buf, sizeof(buf), run, 3, "r2");
    assert(showroom_tracker_on_state(&t, buf, strlen(buf), 300) == SHOWROOM_PARSE_OK);
    assert(t.snap.failed_count == 0);
}

static void test_result_never_mixes_runs(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    const char *old = "{\"v\":1,\"run_id\":\"r1\",\"mode\":\"motion\",\"result\":\"PASS\",\"counts\":{\"pass\":5,\"fail\":0,\"na\":0,\"error\":0},\"failed\":[]}";
    assert(showroom_tracker_on_result(&t, old, strlen(old)) == SHOWROOM_PARSE_OK);

    const char *res = "{\"v\":1,\"seq\":9,\"boot_id\":\"b\",\"state\":\"RESULT\",\"run\":{\"id\":\"r2\",\"mode\":\"light\",\"counts\":{\"pass\":4,\"fail\":1,\"na\":0,\"error\":0}}}";
    assert(showroom_tracker_on_state(&t, res, strlen(res), 100) == SHOWROOM_PARSE_OK);
    assert(t.snap.result_kind == SHOWROOM_RESULT_FAIL);
    assert(strcmp(t.snap.result_mode, "light") == 0);

    /* The old retained result arriving late is ignored */
    assert(showroom_tracker_on_result(&t, old, strlen(old)) == SHOWROOM_PARSE_STALE_SEQ);
    assert(t.snap.result_kind == SHOWROOM_RESULT_FAIL);

    /* Nothing passed and nothing reported is not a pass */
    const char *empty = "{\"v\":1,\"seq\":10,\"boot_id\":\"b\",\"state\":\"RESULT\",\"run\":{\"id\":\"r3\",\"mode\":\"light\"}}";
    assert(showroom_tracker_on_state(&t, empty, strlen(empty), 200) == SHOWROOM_PARSE_OK);
    assert(t.snap.result_kind == SHOWROOM_RESULT_INCOMPLETE);
}

static void test_notices_explain_and_expire(void)
{
    struct showroom_tracker t;
    showroom_tracker_init(&t);
    char buf[256];
    struct showroom_cmd cmd = { .kind = SHOWROOM_CMD_START, .mode = "motion" };
    assert(showroom_tracker_prepare_cmd(&t, &cmd, 1000, buf, sizeof(buf)) > 0);
    const char *ack = "{\"v\":1,\"id\":\"p-000001\",\"ok\":false,\"code\":\"MODE_UNAVAILABLE\",\"state\":\"READY\",\"msg\":\"cam_b(status http=0)\"}";
    assert(showroom_tracker_on_ack(&t, ack, strlen(ack)) == SHOWROOM_PARSE_OK);
    assert(t.snap.notice_msg[0] != '\0' && strstr(t.snap.notice_msg, "http") == NULL);
    showroom_tracker_tick(&t, 1500);
    showroom_tracker_tick(&t, 1500 + SHOWROOM_NOTICE_MS - 1);
    assert(t.snap.notice_msg[0] != '\0');
    assert(showroom_tracker_tick(&t, 1500 + SHOWROOM_NOTICE_MS));
    assert(t.snap.notice_msg[0] == '\0');

    /* A command that never left the panel says so at once, without a timeout later */
    assert(showroom_tracker_prepare_cmd(&t, &cmd, 20000, buf, sizeof(buf)) > 0);
    showroom_tracker_cmd_not_sent(&t);
    assert(t.snap.notice_msg[0] != '\0');
    showroom_tracker_tick(&t, 23500);
    assert(!t.snap.cmd_timeout);
}

static void test_page_texts(void)
{
    char buf[96];
    struct showroom_failed_item item = { .result = "FAIL", .reason = "NOT_LIT" };
    showroom_format_reason(&item, buf, sizeof(buf));
    assert(strcmp(buf, "没看到白灯跟着开关亮灭") == 0);
    strcpy(item.reason, "LOW_MARGIN");
    strcpy(item.result, "NA");
    showroom_format_reason(&item, buf, sizeof(buf));
    assert(strcmp(buf, "没测成（LOW_MARGIN）") == 0);

    showroom_format_device_problem("cam_a(status http=0), duck(robot: no reply)", buf, sizeof(buf));
    assert(strcmp(buf, "鸭子#27、相机A异常") == 0);
    showroom_format_device_problem("cam_a(lamp_roi not set)", buf, sizeof(buf));
    assert(strcmp(buf, "还没设置 #27 的位置") == 0);
    showroom_format_device_problem("连续 3 轮设备异常", buf, sizeof(buf));
    assert(strcmp(buf, "连续 3 轮设备异常") == 0);

    /* As sent on site: an unjudgeable round is a site problem, a slow visitor is not */
    const char *live =
        "{\"v\":1,\"seq\":232,\"boot_id\":\"71727aed\",\"state\":\"RESULT\",\"run\":{\"id\":\"r\",\"mode\":\"light\","
        "\"counts\":{\"pass\":4,\"fail\":0,\"na\":2,\"error\":0},\"result\":\"INCOMPLETE\",\"failed\":["
        "{\"key\":\"qa_lamp_on\",\"label\":\"识别：白灯亮\",\"result\":\"NA\",\"reasons\":[\"baseline_scene_changed\"]},"
        "{\"key\":\"qa_lamp_off\",\"label\":\"识别：白灯灭\",\"result\":\"NA\",\"reasons\":[\"baseline_scene_changed\"]}]}}";
    struct showroom_snapshot site;
    showroom_snapshot_init(&site);
    assert(showroom_parse_state_json(live, strlen(live), &site) == SHOWROOM_PARSE_OK);
    assert(site.failed_count == 2 && showroom_needs_site_check(&site));
    showroom_format_reason(&site.failed[0], buf, sizeof(buf));
    assert(strstr(buf, "baseline") == NULL);
    strcpy(site.failed[0].reason, "VISITOR_TIMEOUT");
    assert(!showroom_needs_site_check(&site));

    /* A light box that is not installed is reported as ok/"disabled" */
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    snap.pf_duck.present = snap.pf_light.present = snap.pf_light.ok = true;
    strcpy(snap.pf_light.msg, "disabled");
    struct showroom_device_view devices[SHOWROOM_DEVICE_MAX];
    assert(showroom_list_devices(&snap, devices) == 1);
    snap.pf_light.ok = false;
    assert(showroom_list_devices(&snap, devices) == 2);
}

int main(void)
{
    test_failed_step_shows_while_running();
    test_result_never_mixes_runs();
    test_notices_explain_and_expire();
    test_page_texts();
    test_mode_availability();
    test_preflight_missing_keys_are_absent();
    test_incomplete_motion_result();
    test_parse_running_example();
    test_boot_id_and_stale_seq();
    test_truncated_state_only_advances_seq();
    test_light_states_and_no_local_prediction();
    test_state_result_with_embedded_failed();
    test_ack_timeout_and_heartbeat_timeout();
    test_result_and_truncation_safety();
    printf("showroom_protocol host tests: ALL PASSED\n");
    return 0;
}
"""


class ShowroomProtocolHostTests(unittest.TestCase):
    def test_showroom_protocol_c_unit_suite(self) -> None:
        proc = compile_and_run_c_test(
            HARNESS_C,
            sources=[
                SHOWROOM_DIR / "showroom_protocol.c",
                PAGES_DIR / "page_showroom_text.c",
                I18N_DIR / "i18n.c",
            ],
            include_dirs=[SHOWROOM_DIR, PAGES_DIR, I18N_DIR],
            ldflags=["-lm"],
            binary_name="test_showroom_protocol",
        )
        self.assertEqual(proc.returncode, 0)

    def test_showroom_text_is_covered_by_the_cjk_fonts(self) -> None:
        paths = [*PAGES_DIR.glob("page_showroom*.c"), SHOWROOM_DIR / "showroom_protocol.c",
                 SHOWROOM_DIR / "runner_glyphs.txt", I18N_DIR / "i18n_strings.def"]
        text = "".join(path.read_text(encoding="utf-8") for path in paths)
        needed = {f"U+{ord(ch):04X}" for ch in text if "\u3000" <= ch <= "\u9fff" or ch >= "\uff00"}
        for size in (18, 24):
            font = (ROOT / "main" / "assets" / f"ui_font_zh{size}.c").read_text(encoding="utf-8")
            self.assertFalse({cp for cp in needed if f"/* {cp} */" not in font})


if __name__ == "__main__":
    unittest.main(verbosity=2)
