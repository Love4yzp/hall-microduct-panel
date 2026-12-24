/*
 * LVGL heap backend (CONFIG_LV_USE_CUSTOM_MALLOC) that keeps widgets in PSRAM.
 *
 * Plain malloc() places every block below CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL in
 * internal RAM. Each page then costs tens of KB there, and the MQTT task can no
 * longer allocate its stack ("Error create mqtt task").
 */
#include "lvgl.h"

#include "esp_heap_caps.h"

#define LV_MEM_CAPS_PSRAM    (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LV_MEM_CAPS_FALLBACK (MALLOC_CAP_DEFAULT | MALLOC_CAP_8BIT)

void lv_mem_init(void)
{
}

void lv_mem_deinit(void)
{
}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes)
{
    (void)mem;
    (void)bytes;
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    (void)pool;
}

void *lv_malloc_core(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, LV_MEM_CAPS_PSRAM, LV_MEM_CAPS_FALLBACK);
}

void *lv_realloc_core(void *p, size_t new_size)
{
    return heap_caps_realloc_prefer(
        p, new_size, 2, LV_MEM_CAPS_PSRAM, LV_MEM_CAPS_FALLBACK);
}

void lv_free_core(void *p)
{
    heap_caps_free(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon_p)
{
    (void)mon_p; /* zeroed by the caller; use heap_caps_* for real numbers */
}

lv_result_t lv_mem_test_core(void)
{
    return LV_RESULT_OK;
}
