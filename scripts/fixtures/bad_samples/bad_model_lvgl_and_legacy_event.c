/* Bad sample: model file calling LVGL, legacy esp_event_post_to, and ignoring command result. */
#include "view_event.h"

void bad_model_tick(lv_obj_t *label, const void *payload)
{
    lv_label_set_text(label, "direct");
    esp_event_post_to(view_event_handle, VIEW_EVENT_BASE, VIEW_EVENT_WIFI_ST, payload, 4, 0);
    view_event_post_command(VIEW_EVENT_SHUTDOWN, NULL, 0);
}
