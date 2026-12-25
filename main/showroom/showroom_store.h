#ifndef SHOWROOM_STORE_H
#define SHOWROOM_STORE_H

#include "showroom_protocol.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Thread-safe latest-snapshot store shared between the showroom model (or sim
 * mock) and the showroom UI pages. Pages read a copy under lock after receiving
 * VIEW_EVENT_SHOWROOM_STATE so VIEW_EVENT_MAX_PAYLOAD_SIZE stays compact.
 */
void showroom_store_init(void);
void showroom_store_set_snapshot(const struct showroom_snapshot *snap);
bool showroom_store_get_snapshot(struct showroom_snapshot *out_snap);

/* Heap scratch snapshot (PSRAM on device). The struct is several KB; do not
 * declare it on a task stack or as a static. Free with showroom_snapshot_free. */
struct showroom_snapshot *showroom_snapshot_alloc(void);
void showroom_snapshot_free(struct showroom_snapshot *snap);
uint32_t showroom_store_publish(const struct showroom_snapshot *snap);
/* Call periodically: repeats the latest VIEW_EVENT_SHOWROOM_STATE if it was dropped. */
void showroom_store_retry_announce(void);

#ifdef __cplusplus
}
#endif

#endif /* SHOWROOM_STORE_H */
