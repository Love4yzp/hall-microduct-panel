#include "i18n.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

struct i18n_entry {
    const char *name;
    const char *zh;
    const char *en;
};

static const struct i18n_entry k_i18n_table[I18N_COUNT] = {
#define X(id, zh, en) { #id, zh, en },
#include "i18n_strings.def"
#undef X
};

static enum app_lang s_lang = APP_LANG_ZH;

enum app_lang i18n_get_lang(void)
{
    return s_lang;
}

bool i18n_set_lang(enum app_lang lang)
{
    if ((unsigned)lang >= (unsigned)APP_LANG_COUNT) {
        return false;
    }
    s_lang = lang;
    return true;
}

enum app_lang i18n_decode_stored(const uint8_t *buf, size_t len, bool read_ok)
{
    if (!read_ok || buf == NULL || len != 1) {
        return APP_LANG_ZH;
    }
    if (buf[0] == (uint8_t)APP_LANG_EN) {
        return APP_LANG_EN;
    }
    return APP_LANG_ZH;
}

static bool ascii_ieq(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

bool i18n_parse_code(const char *code, enum app_lang *out_lang)
{
    if (code == NULL || out_lang == NULL) {
        return false;
    }
    if (ascii_ieq(code, "zh") || ascii_ieq(code, "zh-cn") || ascii_ieq(code, "cn")) {
        *out_lang = APP_LANG_ZH;
        return true;
    }
    if (ascii_ieq(code, "en") || ascii_ieq(code, "en-us") || ascii_ieq(code, "en-gb")) {
        *out_lang = APP_LANG_EN;
        return true;
    }
    return false;
}

const char *i18n_lang_name(enum app_lang lang)
{
    return (lang == APP_LANG_EN) ? "English" : "中文";
}

const char *i18n_str_for(enum app_lang lang, enum i18n_id id)
{
    if ((unsigned)id >= (unsigned)I18N_COUNT) {
        return "";
    }
    return (lang == APP_LANG_EN) ? k_i18n_table[id].en : k_i18n_table[id].zh;
}

const char *i18n_str(enum i18n_id id)
{
    return i18n_str_for(s_lang, id);
}

size_t i18n_string_count(void)
{
    return (size_t)I18N_COUNT;
}

const char *i18n_entry_name(size_t idx)
{
    return (idx < (size_t)I18N_COUNT) ? k_i18n_table[idx].name : NULL;
}

const char *i18n_entry_zh(size_t idx)
{
    return (idx < (size_t)I18N_COUNT) ? k_i18n_table[idx].zh : NULL;
}

const char *i18n_entry_en(size_t idx)
{
    return (idx < (size_t)I18N_COUNT) ? k_i18n_table[idx].en : NULL;
}

/* ── Runner key maps (all text comes from k_i18n_table) ───────────────────── */

struct key_map {
    const char *key;
    enum i18n_id id;
};

struct mode_key_map {
    const char *mode; /* NULL matches any mode */
    const char *key;
    enum i18n_id id;
};

static const struct key_map k_mode_map[] = {
    { "light",  I18N_SR_MODE_LIGHT },
    { "motion", I18N_SR_MODE_MOTION },
};

static const struct mode_key_map k_stage_map[] = {
    { "light",  "prepare",   I18N_SR_STAGE_LIGHT_PREPARE },
    { "light",  "light_on",  I18N_SR_STAGE_LIGHT_ON },
    { "light",  "light_off", I18N_SR_STAGE_LIGHT_OFF },
    { "motion", "prepare",   I18N_SR_STAGE_MOTION_PREPARE },
    { "motion", "stand",     I18N_SR_STAGE_MOTION_STAND },
    { "motion", "sit",       I18N_SR_STAGE_MOTION_SIT },
};

static const struct mode_key_map k_step_map[] = {
    { NULL,     "pre_run_health", I18N_SR_STEP_PRE_RUN_HEALTH },
    { "light",  "lamp_reset",     I18N_SR_STEP_LIGHT_LAMP_RESET },
    { "light",  "duck_sit",       I18N_SR_STEP_LIGHT_DUCK_SIT },
    { "light",  "qa_baseline",    I18N_SR_STEP_LIGHT_QA_BASELINE },
    { "light",  "lamp_on",        I18N_SR_STEP_LIGHT_LAMP_ON },
    { "light",  "qa_lamp_on",     I18N_SR_STEP_LIGHT_QA_LAMP_ON },
    { "light",  "lamp_off",       I18N_SR_STEP_LIGHT_LAMP_OFF },
    { "light",  "qa_lamp_off",    I18N_SR_STEP_LIGHT_QA_LAMP_OFF },
    { "motion", "dyn_start",      I18N_SR_STEP_MOTION_DYN_START },
    { "motion", "visitor_ready",  I18N_SR_STEP_MOTION_VISITOR_READY },
    { "motion", "visitor_stand",  I18N_SR_STEP_MOTION_VISITOR_STAND },
    { "motion", "visitor_sit",    I18N_SR_STEP_MOTION_VISITOR_SIT },
    { "motion", "dyn_stop",       I18N_SR_STEP_MOTION_DYN_STOP },
};

static const struct mode_key_map k_say_map[] = {
    { "light",  "lamp_reset",    I18N_SR_SAY_LIGHT_LAMP_RESET },
    { "light",  "duck_sit",      I18N_SR_SAY_LIGHT_DUCK_SIT },
    { "light",  "qa_baseline",   I18N_SR_SAY_LIGHT_QA_BASELINE },
    { "light",  "lamp_on",       I18N_SR_SAY_LIGHT_LAMP_ON },
    { "light",  "qa_lamp_on",    I18N_SR_SAY_LIGHT_QA_LAMP_ON },
    { "light",  "lamp_off",      I18N_SR_SAY_LIGHT_LAMP_OFF },
    { "light",  "qa_lamp_off",   I18N_SR_SAY_LIGHT_QA_LAMP_OFF },
    { "motion", "dyn_start",     I18N_SR_SAY_MOTION_DYN_START },
    { "motion", "visitor_ready", I18N_SR_SAY_MOTION_VISITOR_READY },
    { "motion", "visitor_stand", I18N_SR_SAY_MOTION_VISITOR_STAND },
    { "motion", "visitor_sit",   I18N_SR_SAY_MOTION_VISITOR_SIT },
    { "motion", "dyn_stop",      I18N_SR_SAY_MOTION_DYN_STOP },
};

static const struct key_map k_reason_map[] = {
    { "NOT_LIT",                      I18N_SR_RSN_NOT_LIT },
    { "STUCK_ON",                     I18N_SR_RSN_STUCK_ON },
    { "WRONG_COLOR",                  I18N_SR_RSN_WRONG_COLOR },
    { "SEQUENCE_INCOMPLETE",          I18N_SR_RSN_SEQUENCE_INCOMPLETE },
    { "VISITOR_TIMEOUT",              I18N_SR_RSN_VISITOR_TIMEOUT },
    { "DUCK_NOT_VISIBLE",             I18N_SR_RSN_DUCK_NOT_VISIBLE },
    { "DUCK_NOT_SITTING",             I18N_SR_RSN_DUCK_NOT_SITTING },
    { "NOT_AVAILABLE",                I18N_SR_RSN_NOT_AVAILABLE },
    { "baseline_scene_changed",       I18N_SR_RSN_BASELINE_SCENE_CHANGED },
    { "scene_moving_during_baseline", I18N_SR_RSN_BASELINE_SCENE_CHANGED },
    { "baseline_unstable",            I18N_SR_RSN_BASELINE_UNSTABLE },
    { "baseline_missing",             I18N_SR_RSN_BASELINE_MISSING },
    { "baseline_expired",             I18N_SR_RSN_BASELINE_EXPIRED },
    { "baseline_roi_mismatch",        I18N_SR_RSN_BASELINE_ROI_MISMATCH },
    { "no_anchor",                    I18N_SR_RSN_NO_ANCHOR },
    { "led_position_ambiguous",       I18N_SR_RSN_LED_POS_AMBIGUOUS },
    { "no_frame",                     I18N_SR_RSN_NO_FRAME },
    { "HEALTH_FAILED",                I18N_SR_RSN_HEALTH_FAILED },
    { "DUCK_BLE",                     I18N_SR_RSN_DUCK_BLE },
    { "DUCK_CMD_FAILED",              I18N_SR_RSN_DUCK_CMD_FAILED },
    { "CAMERA_HTTP",                  I18N_SR_RSN_CAMERA_HTTP },
    { "DYNAMIC_START_FAILED",         I18N_SR_RSN_DYNAMIC_START_FAILED },
    { "DYNAMIC_STOP_FAILED",          I18N_SR_RSN_DYNAMIC_STOP_FAILED },
    { "DYNAMIC_IDLE",                 I18N_SR_RSN_DYNAMIC_IDLE },
    { "STALE_FRAME",                  I18N_SR_RSN_STALE_FRAME },
    { "LAMP_OFF_TARGET",              I18N_SR_RSN_LAMP_OFF_TARGET },
    { "BAD_RESPONSE",                 I18N_SR_RSN_BAD_RESPONSE },
    { "UNKNOWN_KIND",                 I18N_SR_RSN_UNKNOWN_KIND },
    { "DYNAMIC_STALE_SESSION",        I18N_SR_RSN_DYNAMIC_STALE_SESSION },
};

static const struct key_map k_error_code_map[] = {
    { "PREFLIGHT_FAILED", I18N_SR_ERR_PREFLIGHT_FAILED },
    { "LOCKED",           I18N_SR_LOCKED_DEFAULT },
};

static const struct key_map k_device_name_map[] = {
    { "duck",   I18N_SR_DEV_NAME_DUCK },
    { "cam_a",  I18N_SR_DEV_NAME_CAM_A },
    { "cam_b",  I18N_SR_DEV_NAME_CAM_B },
    { "light",  I18N_SR_DEV_NAME_LIGHT },
    { "script", I18N_SR_DEV_NAME_SCRIPT },
};

static bool lookup_key(
    const struct key_map *map, size_t count, const char *key, enum i18n_id *out)
{
    if (key == NULL || key[0] == '\0') {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (strcmp(map[i].key, key) == 0) {
            *out = map[i].id;
            return true;
        }
    }
    return false;
}

static bool lookup_mode_key(
    const struct mode_key_map *map, size_t count,
    const char *mode, const char *key, enum i18n_id *out)
{
    if (key == NULL || key[0] == '\0') {
        return false;
    }
    /* First try exact (mode, key) match, then mode-independent fallback. */
    if (mode != NULL && mode[0] != '\0') {
        for (size_t i = 0; i < count; i++) {
            if (map[i].mode != NULL &&
                strcmp(map[i].mode, mode) == 0 &&
                strcmp(map[i].key, key) == 0) {
                *out = map[i].id;
                return true;
            }
        }
    }
    for (size_t i = 0; i < count; i++) {
        if (map[i].mode == NULL && strcmp(map[i].key, key) == 0) {
            *out = map[i].id;
            return true;
        }
    }
    return false;
}

const char *i18n_mode_label_for(
    enum app_lang lang, const char *mode_key, const char *runner_label)
{
    if (lang == APP_LANG_EN) {
        enum i18n_id id;
        if (lookup_key(k_mode_map, sizeof(k_mode_map) / sizeof(k_mode_map[0]), mode_key, &id)) {
            return i18n_str_for(lang, id);
        }
    }
    if (runner_label != NULL && runner_label[0] != '\0') {
        return runner_label;
    }
    return (mode_key != NULL) ? mode_key : "";
}

const char *i18n_mode_label(const char *mode_key, const char *runner_label)
{
    return i18n_mode_label_for(s_lang, mode_key, runner_label);
}

const char *i18n_mode_short_for(enum app_lang lang, const char *mode_key)
{
    if (mode_key != NULL && strcmp(mode_key, "motion") == 0) {
        return i18n_str_for(lang, I18N_SR_MODE_SHORT_MOTION);
    }
    return i18n_str_for(lang, I18N_SR_MODE_SHORT_LIGHT);
}

const char *i18n_mode_short(const char *mode_key)
{
    return i18n_mode_short_for(s_lang, mode_key);
}

const char *i18n_stage_label_for(
    enum app_lang lang, const char *mode_key, const char *stage_key,
    const char *runner_label)
{
    if (lang == APP_LANG_EN) {
        enum i18n_id id;
        if (lookup_mode_key(
                k_stage_map, sizeof(k_stage_map) / sizeof(k_stage_map[0]),
                mode_key, stage_key, &id)) {
            return i18n_str_for(lang, id);
        }
    }
    if (runner_label != NULL && runner_label[0] != '\0') {
        return runner_label;
    }
    return (stage_key != NULL) ? stage_key : "";
}

const char *i18n_stage_label(
    const char *mode_key, const char *stage_key, const char *runner_label)
{
    return i18n_stage_label_for(s_lang, mode_key, stage_key, runner_label);
}

const char *i18n_step_label_for(
    enum app_lang lang, const char *mode_key, const char *step_key,
    const char *runner_label)
{
    if (lang == APP_LANG_EN) {
        enum i18n_id id;
        if (lookup_mode_key(
                k_step_map, sizeof(k_step_map) / sizeof(k_step_map[0]),
                mode_key, step_key, &id)) {
            return i18n_str_for(lang, id);
        }
    }
    if (runner_label != NULL && runner_label[0] != '\0') {
        return runner_label;
    }
    return (step_key != NULL) ? step_key : "";
}

const char *i18n_step_label(
    const char *mode_key, const char *step_key, const char *runner_label)
{
    return i18n_step_label_for(s_lang, mode_key, step_key, runner_label);
}

const char *i18n_step_say_for(
    enum app_lang lang, const char *mode_key, const char *step_key,
    const char *runner_say)
{
    if (runner_say == NULL || runner_say[0] == '\0') {
        return "";
    }
    if (lang == APP_LANG_EN) {
        enum i18n_id id;
        if (lookup_mode_key(
                k_say_map, sizeof(k_say_map) / sizeof(k_say_map[0]),
                mode_key, step_key, &id)) {
            return i18n_str_for(lang, id);
        }
    }
    return runner_say;
}

const char *i18n_step_say(
    const char *mode_key, const char *step_key, const char *runner_say)
{
    return i18n_step_say_for(s_lang, mode_key, step_key, runner_say);
}

const char *i18n_reason_text_for(enum app_lang lang, const char *reason_code)
{
    enum i18n_id id;
    if (lookup_key(k_reason_map, sizeof(k_reason_map) / sizeof(k_reason_map[0]), reason_code, &id)) {
        return i18n_str_for(lang, id);
    }
    return NULL;
}

const char *i18n_reason_text(const char *reason_code)
{
    return i18n_reason_text_for(s_lang, reason_code);
}

const char *i18n_error_code_text_for(enum app_lang lang, const char *error_code)
{
    enum i18n_id id;
    if (lookup_key(
            k_error_code_map, sizeof(k_error_code_map) / sizeof(k_error_code_map[0]),
            error_code, &id)) {
        return i18n_str_for(lang, id);
    }
    return NULL;
}

const char *i18n_error_code_text(const char *error_code)
{
    return i18n_error_code_text_for(s_lang, error_code);
}

const char *i18n_device_name_for(enum app_lang lang, const char *device_key)
{
    enum i18n_id id;
    if (lookup_key(
            k_device_name_map, sizeof(k_device_name_map) / sizeof(k_device_name_map[0]),
            device_key, &id)) {
        return i18n_str_for(lang, id);
    }
    return (device_key != NULL) ? device_key : "";
}

const char *i18n_device_name(const char *device_key)
{
    return i18n_device_name_for(s_lang, device_key);
}

void i18n_format_device_problem_for(
    enum app_lang lang, const char *msg, char *buf, size_t size)
{
    if (buf == NULL || size == 0) {
        return;
    }
    if (msg == NULL) {
        msg = "";
    }
    static const struct {
        const char *token;
        enum i18n_id id;
    } k_devices[] = {
        { "duck(",  I18N_SR_DEV_SHORT_DUCK },
        { "cam_a(", I18N_SR_DEV_SHORT_CAM_A },
        { "cam_b(", I18N_SR_DEV_SHORT_CAM_B },
        { "light(", I18N_SR_DEV_SHORT_LIGHT },
    };
    if (strstr(msg, "lamp_roi not set") != NULL) {
        snprintf(buf, size, "%s", i18n_str_for(lang, I18N_SR_DEV_PROB_LAMP_ROI));
        return;
    }
    const char *sep = i18n_str_for(lang, I18N_SR_DEV_PROB_SEP);
    char names[96];
    size_t used = 0;
    names[0] = '\0';
    for (size_t i = 0; i < sizeof(k_devices) / sizeof(k_devices[0]); i++) {
        if (strstr(msg, k_devices[i].token) != NULL && used < sizeof(names)) {
            int n = snprintf(
                names + used, sizeof(names) - used, "%s%s",
                used ? sep : "", i18n_str_for(lang, k_devices[i].id));
            if (n > 0) {
                used += (size_t)n;
                if (used >= sizeof(names)) {
                    used = sizeof(names) - 1;
                }
            }
        }
    }
    if (used == 0) {
        snprintf(
            buf, size, "%s",
            msg[0] ? msg : i18n_str_for(lang, I18N_SR_DEV_PROB_UNAVAILABLE));
    } else {
        snprintf(
            buf, size, i18n_str_for(lang, I18N_SR_DEV_PROB_SUFFIX_FMT), names);
    }
}

void i18n_format_locked_error_for(
    enum app_lang lang, const char *error_code, const char *error_msg,
    int fail_streak, char *buf, size_t size)
{
    if (buf == NULL || size == 0) {
        return;
    }
    if (error_msg == NULL) {
        error_msg = "";
    }
    if (lang == APP_LANG_EN) {
        if (error_msg[0] == '\0') {
            snprintf(buf, size, "%s", i18n_str_for(lang, I18N_SR_LOCKED_DEFAULT));
            return;
        }
        int parsed_n = 0;
        if (sscanf(error_msg, "连续 %d 轮设备异常", &parsed_n) == 1 && parsed_n > 0) {
            snprintf(buf, size, i18n_str_for(lang, I18N_SR_LOCKED_STREAK_FMT), parsed_n);
            return;
        }
        if (error_code != NULL && strcmp(error_code, "LOCKED") == 0) {
            if (fail_streak > 0) {
                snprintf(buf, size, i18n_str_for(lang, I18N_SR_LOCKED_STREAK_FMT), fail_streak);
                return;
            }
            snprintf(buf, size, "%s", i18n_str_for(lang, I18N_SR_LOCKED_DEFAULT));
            return;
        }
        snprintf(buf, size, "%s", error_msg);
        return;
    }
    snprintf(
        buf, size, "%s",
        error_msg[0] ? error_msg : i18n_str_for(lang, I18N_SR_LOCKED_DEFAULT));
}

void i18n_format_idle_error_for(
    enum app_lang lang, const char *error_code, const char *error_msg,
    char *buf, size_t size)
{
    if (buf == NULL || size == 0) {
        return;
    }
    if (error_msg == NULL) {
        error_msg = "";
    }
    if (lang == APP_LANG_EN) {
        if (strstr(error_msg, "duck(") != NULL ||
            strstr(error_msg, "cam_a(") != NULL ||
            strstr(error_msg, "cam_b(") != NULL ||
            strstr(error_msg, "light(") != NULL ||
            strstr(error_msg, "lamp_roi not set") != NULL) {
            i18n_format_device_problem_for(lang, error_msg, buf, size);
            return;
        }
        const char *mapped = i18n_error_code_text_for(lang, error_code);
        if (mapped != NULL) {
            snprintf(buf, size, "%s", mapped);
            return;
        }
    }
    snprintf(buf, size, "%s", error_msg);
}
