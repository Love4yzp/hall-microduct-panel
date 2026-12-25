#ifndef PAGE_SHOWROOM_H
#define PAGE_SHOWROOM_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void page_showroom_create(lv_obj_t *tile);
void page_showroom_subscribe(void);

/* Enlarge judged photo `slot` (0 = lamp on, 1 = lamp off). Simulator tests
 * call this to capture the enlarged view without synthesising a tap. */
void showroom_ui_open_zoom(int slot);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_SHOWROOM_H */
