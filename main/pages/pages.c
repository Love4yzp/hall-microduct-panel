#include "pages.h"

#include "lv_port.h"
#include "nav.h"
#include "page_showroom.h"
#include "page_showroom_maint.h"
#include "page_style.h"
#include "page_wled.h"

#include <stddef.h>

/*
 * Default business page table — Showroom QA Controller priority.
 * Original HA page sources (page_sensor_data, page_ha_ctrl, page_ha_mix) remain
 * preserved in main/pages/ for reuse, while the active tile table exposes only
 * the showroom remote, maintenance, and LED strip pages to avoid confusing visitors.
 */
static const nav_page_desc_t k_default_pages[] = {
    {
        .id = "showroom",
        .create = page_showroom_create,
        .subscribe = page_showroom_subscribe,
    },
    {
        .id = "showroom_maint",
        .create = page_showroom_maint_create,
        .subscribe = page_showroom_maint_subscribe,
    },
    {
        .id = "wled",
        .create = page_wled_create,
        .subscribe = page_wled_subscribe,
    },
};

int pages_register_all(void)
{
    lv_port_sem_take();
    page_style_init();
    lv_port_sem_give();

    return nav_register_pages(
        k_default_pages,
        sizeof(k_default_pages) / sizeof(k_default_pages[0]));
}
