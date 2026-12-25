#include "page_showroom_text.h"

#include "showroom_stations.h"

#include <stdio.h>
#include <string.h>

const char *showroom_state_text(enum showroom_state_kind state)
{
    switch (state) {
        case SHOWROOM_STATE_IDLE:      return "待机";
        case SHOWROOM_STATE_PREFLIGHT: return "自检中";
        case SHOWROOM_STATE_READY:     return "就绪";
        case SHOWROOM_STATE_RUNNING:   return "检测中";
        case SHOWROOM_STATE_ABORTING:  return "正在复位";
        case SHOWROOM_STATE_RESULT:    return "显示结果";
        case SHOWROOM_STATE_LOCKED:    return "已锁定";
        default:                       return "等待状态";
    }
}

const char *showroom_step_result_text(const char *result)
{
    if (strcmp(result, "NA") == 0) {
        return "没测成";
    }
    return strcmp(result, "ERROR") == 0 ? "设备异常" : "未通过";
}

void showroom_format_reason(
    const struct showroom_failed_item *item, char *buf, size_t size)
{
    static const struct {
        const char *code;
        const char *text;
    } k_reasons[] = {
        /* The camera only knows what it saw, not whether the lamp is broken. */
        {"NOT_LIT", "没看到白灯跟着开关亮灭"},
        {"STUCK_ON", "熄灯后相机仍看到亮光"},
        {"WRONG_COLOR", "灯的颜色不对"},
        {"SEQUENCE_INCOMPLETE", "没有看到完整的坐下、站立动作"},
        {"VISITOR_TIMEOUT", "没有在时限内完成动作"},
        {"DUCK_NOT_VISIBLE", "相机画面里看不到鸭子"},
        {"DUCK_NOT_SITTING", "鸭子没有坐好"},
        {"NOT_AVAILABLE", "相机无法判断"},
        /* Camera sub-reasons, sent in lower case */
        {"baseline_scene_changed", "相机画面里有东西在动，请清空背景"},
        {"scene_moving_during_baseline", "相机画面里有东西在动，请清空背景"},
        {"baseline_unstable", "相机画面不稳定，请清空背景"},
        {"baseline_missing", "相机没有拍到全灭底图"},
        {"baseline_expired", "全灭底图已过期，请重新检测"},
        {"baseline_roi_mismatch", "鸭子的位置变了，请重新检测"},
        {"no_anchor", "相机找不到鸭子的灯"},
        {"led_position_ambiguous", "相机分不清是哪一盏灯"},
        {"no_frame", "相机没有画面"},
        {"HEALTH_FAILED", "开始前检查到设备异常"},
        {"DUCK_BLE", "鸭子连接中断"},
        {"DUCK_CMD_FAILED", "鸭子没有执行命令"},
        {"CAMERA_HTTP", "相机没有响应"},
        {"DYNAMIC_START_FAILED", "相机无法开始录像"},
        {"DYNAMIC_STOP_FAILED", "相机没有返回录像结果"},
        {"DYNAMIC_IDLE", "相机录像意外停止"},
        {"STALE_FRAME", "相机没有给出新画面"},
        {"LAMP_OFF_TARGET", "灯没对准，请摆正 " SHOWROOM_LIGHT_DUCK},
        {"BAD_RESPONSE", "相机返回的数据不对"},
        {"UNKNOWN_KIND", "检测程序不支持这一步"},
        {"DYNAMIC_STALE_SESSION", "相机录像状态不对，请重试"},
    };
    for (size_t i = 0; i < sizeof(k_reasons) / sizeof(k_reasons[0]); i++) {
        if (strcmp(k_reasons[i].code, item->reason) == 0) {
            snprintf(buf, size, "%s", k_reasons[i].text);
            return;
        }
    }
    const char *generic = showroom_step_result_text(item->result);
    if (item->reason[0] != '\0') {
        snprintf(buf, size, "%s（%s）", generic, item->reason);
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
    static const struct {
        const char *token;
        const char *name;
    } k_devices[] = {
        {"duck(", "鸭子" SHOWROOM_LIGHT_DUCK},
        {"cam_a(", "相机A"},
        {"cam_b(", "相机B"},
        {"light(", "灯箱"},
    };
    if (strstr(msg, "lamp_roi not set") != NULL) {
        /* The camera works; the site setup is not finished. */
        snprintf(buf, size, "还没设置 " SHOWROOM_LIGHT_DUCK " 的位置");
        return;
    }
    size_t used = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof(k_devices) / sizeof(k_devices[0]); i++) {
        if (strstr(msg, k_devices[i].token) != NULL && used < size) {
            used += (size_t)snprintf(
                buf + used, size - used, "%s%s", used ? "、" : "", k_devices[i].name);
        }
    }
    if (used == 0) {
        snprintf(buf, size, "%s", msg[0] ? msg : "暂不可用");
    } else if (used < size) {
        snprintf(buf + used, size - used, "异常");
    }
}

void showroom_format_mode_name(
    const struct showroom_snapshot *snap, const char *mode, char *buf, size_t size)
{
    const char *label = mode;
    for (uint8_t i = 0; i < snap->mode_count; i++) {
        if (strcmp(snap->modes[i].key, mode) == 0 && snap->modes[i].label[0] != '\0') {
            label = snap->modes[i].label;
            break;
        }
    }
    snprintf(buf, size, "%s", label);
    char *suffix = strstr(buf, " · 不可用");
    if (suffix != NULL) {
        *suffix = '\0';
    }
}

size_t showroom_list_devices(
    const struct showroom_snapshot *snap, struct showroom_device_view *out)
{
    const struct showroom_device_view all[SHOWROOM_DEVICE_MAX] = {
        {"灯光鸭子 " SHOWROOM_LIGHT_DUCK, &snap->pf_duck},
        {"相机A · 拍 " SHOWROOM_LIGHT_DUCK, &snap->pf_cam_a},
        {"相机B · 拍 " SHOWROOM_MOTION_DUCK, &snap->pf_cam_b},
        {"灯箱", &snap->pf_light},
        {"脚本", &snap->pf_script},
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
