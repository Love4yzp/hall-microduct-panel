#ifndef MOCK_SHOWROOM_H
#define MOCK_SHOWROOM_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize simulator showroom mock data.
 * Reads SIM_SHOWROOM_STATE env var:
 *   idle | preflight | ready (default) | ready_partial | running |
 *   motion | motion_timeout | aborting | result | locked | offline
 * Feeds realistic PROTOCOL.md JSON through the real showroom_protocol parser
 * and showroom_store, and subscribes to VIEW_EVENT_SHOWROOM_CMD for interactive
 * simulator clicks.
 */
void mock_showroom_start(void);

#ifdef __cplusplus
}
#endif

#endif /* MOCK_SHOWROOM_H */
