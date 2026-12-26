#include "page_showroom_text.h"

#include "i18n.h"

#include <stdio.h>
#include <string.h>

const char *showroom_state_text(enum showroom_state_kind state)
{
    switch (state) {
        case SHOWROOM_STATE_IDLE:      return i18n_str(I18N_SR_STATE_IDLE);
        case SHOWROOM_STATE_PREFLIGHT: return i18n_str(I18N_SR_STATE_PREFLIGHT);
        case SHOWROOM_STATE_READY:     return i18n_str(I18N_SR_STATE_READY);
        case SHOWROOM_STATE_RUNNING:   return i18n_str(I18N_SR_STATE_RUNNING);
        case SHOWROOM_STATE_ABORTING:  return i18n_str(I18N_SR_STATE_ABORTING);
        case SHOWROOM_STATE_RESULT:    return i18n_str(I18N_SR_STATE_RESULT);
        case SHOWROOM_STATE_LOCKED:    return i18n_str(I18N_SR_STATE_LOCKED);
        default:                       return i18n_str(I18N_SR_STATE_UNKNOWN);
    }
}

const char *showroom_step_result_text(const char *result)
{
    if (strcmp(result, "NA") == 0) {
        return i18n_str(I18N_SR_STEP_RES_NA);
    }
    return strcmp(result, "ERROR") == 0
        ? i18n_str(I18N_SR_STEP_RES_ERROR)
        : i18n_str(I18N_SR_STEP_RES_FAIL);
}

void showroom_format_reason(
    const struct showroom_failed_item *item, char *buf, size_t size)
{
    const char *known = i18n_reason_text(item->reason);
    if (known != NULL) {
        snprintf(buf, size, "%s", known);
        return;
    }
    const char *generic = showroom_step_result_text(item->result);
    if (item->reason[0] != '\0') {
        snprintf(buf, size, i18n_str(I18N_SR_REASON_UNKNOWN_FMT), generic, item->reason);
    } else {
        snprintf(buf, size, "%s", generic);
    }
}

bool showroom_needs_site_check(const struct showroom_snapshot *snap)
{
    if (snap->result_kind != SHOWROOM_RESULT_INCOMPLETE || snap->count_error > 0 ||
        snap->failed_count == 0) {
        return false;
    }
    return strcmp(snap->failed[0].reason, "VISITOR_TIMEOUT") != 0;
}

void showroom_format_device_problem(const char *msg, char *buf, size_t size)
{
    i18n_format_device_problem_for(i18n_get_lang(), msg, buf, size);
}

void showroom_format_notice(
    const struct showroom_snapshot *snap, char *buf, size_t size)
{
    if (buf == NULL || size == 0) {
        return;
    }
    if (snap == NULL) {
        buf[0] = '\0';
        return;
    }
    switch (snap->notice_kind) {
        case SHOWROOM_NOTICE_BUSY:
            snprintf(buf, size, "%s", i18n_str(I18N_SR_NOTICE_BUSY));
            return;
        case SHOWROOM_NOTICE_MODE_UNAVAILABLE:
            snprintf(buf, size, "%s", i18n_str(I18N_SR_NOTICE_MODE_UNAVAIL));
            return;
        case SHOWROOM_NOTICE_CMD_NOT_SENT:
            snprintf(buf, size, "%s", i18n_str(I18N_SR_NOTICE_NOT_SENT));
            return;
        case SHOWROOM_NOTICE_ACK_TIMEOUT:
            snprintf(buf, size, "%s", i18n_str(I18N_SR_NOTICE_TIMEOUT));
            return;
        case SHOWROOM_NOTICE_REJECTED_CODE:
            snprintf(
                buf, size, i18n_str(I18N_SR_NOTICE_REJECTED_FMT),
                snap->notice_code);
            return;
        case SHOWROOM_NOTICE_RAW_MSG:
        default:
            snprintf(buf, size, "%s", snap->notice_msg);
            return;
    }
}

void showroom_format_mode_name(
    const struct showroom_snapshot *snap, const char *mode, char *buf, size_t size)
{
    const char *runner_label = "";
    for (uint8_t i = 0; i < snap->mode_count; i++) {
        if (strcmp(snap->modes[i].key, mode) == 0 && snap->modes[i].label[0] != '\0') {
            runner_label = snap->modes[i].label;
            break;
        }
    }
    const char *chosen = i18n_mode_label(mode, runner_label);
    snprintf(buf, size, "%s", chosen);
    char *zh_suffix = strstr(buf, i18n_str_for(APP_LANG_ZH, I18N_SR_MODE_UNAVAIL_SUFFIX));
    if (zh_suffix != NULL) {
        *zh_suffix = '\0';
    }
    char *en_suffix = strstr(buf, i18n_str_for(APP_LANG_EN, I18N_SR_MODE_UNAVAIL_SUFFIX));
    if (en_suffix != NULL) {
        *en_suffix = '\0';
    }
}

size_t showroom_list_devices(
    const struct showroom_snapshot *snap, struct showroom_device_view *out)
{
    const struct showroom_device_view all[SHOWROOM_DEVICE_MAX] = {
        {i18n_device_name("duck"),   &snap->pf_duck},
        {i18n_device_name("cam_a"),  &snap->pf_cam_a},
        {i18n_device_name("cam_b"),  &snap->pf_cam_b},
        {i18n_device_name("light"),  &snap->pf_light},
        {i18n_device_name("script"), &snap->pf_script},
    };
    size_t count = 0;
    for (size_t i = 0; i < SHOWROOM_DEVICE_MAX; i++) {
        const struct showroom_preflight_item *item = all[i].item;
        if (!item->present ||
            (item == &snap->pf_light && item->ok && strcmp(item->msg, "disabled") == 0)) {
            continue;
        }
        out[count++] = all[i];
    }
    return count;
}
