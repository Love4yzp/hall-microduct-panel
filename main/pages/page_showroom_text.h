#ifndef PAGE_SHOWROOM_TEXT_H
#define PAGE_SHOWROOM_TEXT_H

#include "showroom_protocol.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Chinese copy for protocol values, shared by the showroom pages. */

const char *showroom_state_text(enum showroom_state_kind state);

/* What a step result ("FAIL" / "NA" / "ERROR") means. */
const char *showroom_step_result_text(const char *result);

/* Why a step did not pass; unknown codes stay visible after the generic text. */
void showroom_format_reason(
    const struct showroom_failed_item *item, char *buf, size_t size);

/*
 * True when the round could not be judged because of the site (camera view,
 * duck position), so simply trying again will not help.
 */
bool showroom_needs_site_check(const struct showroom_snapshot *snap);

/* Turns "cam_a(status http=0), duck(...)" into "相机A、灯光鸭子异常". */
void showroom_format_device_problem(const char *msg, char *buf, size_t size);

/* Mode name without the runner's " · 不可用" suffix. */
void showroom_format_mode_name(
    const struct showroom_snapshot *snap, const char *mode, char *buf, size_t size);

/* One self-check device. */
struct showroom_device_view {
    const char *name;
    const struct showroom_preflight_item *item;
};
#define SHOWROOM_DEVICE_MAX 5

/*
 * Devices the runner actually checks, in display order. A light box reported as
 * "disabled" is not installed and is left out.
 */
size_t showroom_list_devices(
    const struct showroom_snapshot *snap, struct showroom_device_view *out);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_SHOWROOM_TEXT_H */
