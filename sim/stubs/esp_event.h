#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>

typedef const char *esp_event_base_t;
typedef void *esp_event_loop_handle_t;
typedef void (*esp_event_handler_t)(void *, esp_event_base_t, int32_t, void *);

#define ESP_EVENT_DECLARE_BASE(id) extern esp_event_base_t const id
#ifndef portMAX_DELAY
#define portMAX_DELAY 0xffffffffU
#endif

static inline esp_err_t esp_event_post_to(
    esp_event_loop_handle_t loop, esp_event_base_t base, int32_t id,
    const void *data, size_t size, uint32_t ticks)
{
    (void)loop; (void)base; (void)id; (void)data; (void)size; (void)ticks;
    return ESP_OK;
}
