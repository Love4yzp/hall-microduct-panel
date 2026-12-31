/* Bad sample: business page importing transport internals and using absolute positioning. */
#include "lvgl.h"
#include "mqtt_client.h"

void page_bad_create(lv_obj_t *tile)
{
    lv_obj_t *card = lv_obj_create(tile);
    lv_obj_set_pos(card, 16, 24);
}
