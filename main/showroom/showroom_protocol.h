#ifndef SHOWROOM_PROTOCOL_H
#define SHOWROOM_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHOWROOM_TOPIC_PREFIX_DEFAULT "mdqa/showroom/v1"
#define SHOWROOM_TOPIC_PREFIX_MAX     64
#define SHOWROOM_MAX_MSG_BYTES        2048
#define SHOWROOM_MAX_MODES            6
#define SHOWROOM_MAX_FAILED           12

#define SHOWROOM_ACK_TIMEOUT_MS               3000U
#define SHOWROOM_RUNNING_HEARTBEAT_TIMEOUT_MS 5000U
#define SHOWROOM_NOTICE_MS                    6000U

enum showroom_state_kind {
    SHOWROOM_STATE_UNKNOWN = 0,
    SHOWROOM_STATE_IDLE,
    SHOWROOM_STATE_PREFLIGHT,
    SHOWROOM_STATE_READY,
    SHOWROOM_STATE_RUNNING,
    SHOWROOM_STATE_ABORTING,
    SHOWROOM_STATE_RESULT,
    SHOWROOM_STATE_LOCKED,
};

enum showroom_result_kind {
    SHOWROOM_RESULT_NONE = 0,
    SHOWROOM_RESULT_PASS,
    SHOWROOM_RESULT_FAIL,
    SHOWROOM_RESULT_INCOMPLETE,
    SHOWROOM_RESULT_ABORTED,
};

enum showroom_light_state {
    SHOWROOM_LIGHT_UNKNOWN = 0,
    SHOWROOM_LIGHT_OFF,
    SHOWROOM_LIGHT_ON,
};

enum showroom_notice_kind {
    SHOWROOM_NOTICE_NONE = 0,
    SHOWROOM_NOTICE_BUSY,
    SHOWROOM_NOTICE_MODE_UNAVAILABLE,
    SHOWROOM_NOTICE_CMD_NOT_SENT,
    SHOWROOM_NOTICE_ACK_TIMEOUT,
    SHOWROOM_NOTICE_REJECTED_CODE,
    SHOWROOM_NOTICE_RAW_MSG,
};

enum showroom_cmd_kind {
    SHOWROOM_CMD_PREFLIGHT = 0,
    SHOWROOM_CMD_START,
    SHOWROOM_CMD_ABORT,
    SHOWROOM_CMD_RESET,
    SHOWROOM_CMD_UNLOCK,
    SHOWROOM_CMD_DUCK_RESET,
    SHOWROOM_CMD_LIGHT,
};

enum showroom_parse_result {
    SHOWROOM_PARSE_OK = 0,
    SHOWROOM_PARSE_STALE_SEQ,
    SHOWROOM_PARSE_TOO_LARGE,
    SHOWROOM_PARSE_INVALID,
};

struct showroom_cmd {
    enum showroom_cmd_kind kind;
    char mode[24];
    bool on;
};

struct showroom_preflight_item {
    bool present;
    bool ok;
    char msg[48];
};

struct showroom_mode_info {
    char key[24];
    char label[48];
    int32_t eta_s;
    bool ok;      /* can start now; true when the runner does not report it */
    char msg[64]; /* why it cannot start */
};

struct showroom_failed_item {
    char key[32];
    char label[64];
    char result[16];
    char reason[32];
};

struct showroom_ack {
    int32_t version;
    char id[36];
    bool ok;
    char code[24];
    enum showroom_state_kind state;
    char msg[96];
};

struct showroom_snapshot {
    /* From $P/state */
    bool has_state;
    uint32_t seq;
    char boot_id[16];
    enum showroom_state_kind state;

    uint8_t mode_count;
    struct showroom_mode_info modes[SHOWROOM_MAX_MODES];

    char duck_sn[32];
    char duck_name[48];

    bool preflight_ok;
    bool has_battery_v;
    float battery_v;
    struct showroom_preflight_item pf_duck;
    struct showroom_preflight_item pf_script;
    struct showroom_preflight_item pf_cam_a;
    struct showroom_preflight_item pf_cam_b;
    struct showroom_preflight_item pf_light;

    bool has_run;
    char run_id[48];
    char run_mode[24];
    float elapsed_s;
    int32_t eta_s;

    int32_t stage_idx;
    int32_t stage_total;
    char stage_key[24];
    char stage_label[48];

    int32_t step_idx;
    int32_t step_total;
    char step_key[32];
    char step_label[64];
    char step_cam[8];
    int32_t step_attempt;
    char step_say[160];

    int32_t count_pass;
    int32_t count_fail;
    int32_t count_na;
    int32_t count_error;

    int32_t fail_streak;
    bool has_error;
    char error_code[32];
    char error_msg[128];
    char dashboard_url[128];

    /* From $P/result (or derived from run.counts when in RESULT) */
    bool has_result;
    char result_run_id[48];
    char result_mode[24];
    enum showroom_result_kind result_kind;
    float result_duration_s;
    /* While RUNNING: failures of this run so far, collected from $P/step. */
    uint8_t failed_count;
    struct showroom_failed_item failed[SHOWROOM_MAX_FAILED];

    /* Runtime / link health state */
    bool mqtt_connected;
    bool runner_online;
    bool offline_overlay;
    enum showroom_light_state light_state;
    bool cmd_timeout;
    uint8_t notice_kind; /* enum showroom_notice_kind */
    char notice_code[24];
    char notice_msg[96];
};

struct showroom_tracker {
    uint32_t next_cmd_seq;
    bool pending_ack;
    char pending_cmd_id[36];
    uint64_t pending_cmd_ms;
    uint64_t notice_since_ms; /* 0: stamped by the next tick */
    bool runner_online_known;
    bool runner_online;
    bool has_running_heartbeat;
    uint64_t last_running_state_ms;
    struct showroom_snapshot snap;
};

/* Pure protocol helpers */
void showroom_snapshot_init(struct showroom_snapshot *snap);
const char *showroom_state_name(enum showroom_state_kind state);
const char *showroom_result_name(enum showroom_result_kind result);
const char *showroom_cmd_name(enum showroom_cmd_kind kind);

enum showroom_parse_result showroom_parse_state_json(
    const char *json, size_t len, struct showroom_snapshot *snap);
enum showroom_parse_result showroom_parse_result_json(
    const char *json, size_t len, struct showroom_snapshot *snap);
enum showroom_parse_result showroom_parse_ack_json(
    const char *json, size_t len, struct showroom_ack *ack);

int showroom_format_cmd_json(
    char *out,
    size_t out_size,
    uint32_t cmd_seq,
    const struct showroom_cmd *cmd,
    char *out_id,
    size_t out_id_size);

/* Pure tracker state machine (seq, ack timeout, runner online & heartbeat) */
void showroom_tracker_init(struct showroom_tracker *tracker);
bool showroom_tracker_on_mqtt_connected(
    struct showroom_tracker *tracker, bool connected);
bool showroom_tracker_on_runner_online(
    struct showroom_tracker *tracker,
    const char *payload,
    size_t len,
    uint64_t now_ms);
enum showroom_parse_result showroom_tracker_on_state(
    struct showroom_tracker *tracker,
    const char *json,
    size_t len,
    uint64_t now_ms);
enum showroom_parse_result showroom_tracker_on_result(
    struct showroom_tracker *tracker,
    const char *json,
    size_t len);
/* $P/step: records a failed step of the current run so it shows immediately.
 * Returns STALE_SEQ when the event changes nothing on screen. */
enum showroom_parse_result showroom_tracker_on_step(
    struct showroom_tracker *tracker,
    const char *json,
    size_t len);
enum showroom_parse_result showroom_tracker_on_ack(
    struct showroom_tracker *tracker,
    const char *json,
    size_t len);
int showroom_tracker_prepare_cmd(
    struct showroom_tracker *tracker,
    const struct showroom_cmd *cmd,
    uint64_t now_ms,
    char *out_json,
    size_t out_size);
/* The command never left the panel (MQTT offline or queue full). */
void showroom_tracker_cmd_not_sent(struct showroom_tracker *tracker);
bool showroom_tracker_tick(struct showroom_tracker *tracker, uint64_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* SHOWROOM_PROTOCOL_H */
