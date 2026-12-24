#ifndef PAGE_WLED_H
#define PAGE_WLED_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void page_wled_create(lv_obj_t *tile);
void page_wled_subscribe(void);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_WLED_H */
