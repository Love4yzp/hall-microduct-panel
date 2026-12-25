#include "showroom_store.h"

#include "view_data_types.h"
#include "view_event.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
static SemaphoreHandle_t s_lock = NULL;
#endif

static struct showroom_snapshot s_snapshot;
static uint32_t s_revision = 0;
static atomic_bool s_announce_pending;
static bool s_initialized = false;

static void store_lock(void)
{
#ifdef ESP_PLATFORM
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
#endif
}

static void store_unlock(void)
{
#ifdef ESP_PLATFORM
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
#endif
}

void showroom_store_init(void)
{
    if (s_initialized) {
        return;
    }
#ifdef ESP_PLATFORM
    s_lock = xSemaphoreCreateMutex();
#endif
    showroom_snapshot_init(&s_snapshot);
    s_snapshot.offline_overlay = true;
    s_revision = 0;
    s_initialized = true;
}

void showroom_store_set_snapshot(const struct showroom_snapshot *snap)
{
    if (snap == NULL) {
        return;
    }
    if (!s_initialized) {
        showroom_store_init();
    }
    store_lock();
    s_snapshot = *snap;
    s_revision++;
    store_unlock();
}

bool showroom_store_get_snapshot(struct showroom_snapshot *out_snap)
{
    if (out_snap == NULL) {
        return false;
    }
    if (!s_initialized) {
        showroom_store_init();
    }
    store_lock();
    *out_snap = s_snapshot;
    store_unlock();
    return true;
}

/* Pages repaint only on this event, so one that was dropped must be sent again. */
static void announce(uint32_t revision)
{
    struct view_data_showroom_state evt = {
        .revision = revision,
    };
    view_event_delivery_t delivery =
        view_event_publish_state(VIEW_EVENT_SHOWROOM_STATE, &evt, sizeof(evt));
    if (delivery != VIEW_EVENT_DELIVERY_ENQUEUED &&
        delivery != VIEW_EVENT_DELIVERY_COALESCED) {
        atomic_store(&s_announce_pending, true);
    }
}

void showroom_store_retry_announce(void)
{
    if (!atomic_exchange(&s_announce_pending, false)) {
        return;
    }
    store_lock();
    uint32_t rev = s_revision;
    store_unlock();
    announce(rev);
}

uint32_t showroom_store_publish(const struct showroom_snapshot *snap)
{
    if (snap == NULL) {
        return 0;
    }
    if (!s_initialized) {
        showroom_store_init();
    }
    store_lock();
    s_snapshot = *snap;
    s_revision++;
    uint32_t rev = s_revision;
    store_unlock();

    announce(rev);
    return rev;
}

struct showroom_snapshot *showroom_snapshot_alloc(void)
{
    /* Several KB: never put it on a task stack or in internal .bss. */
#ifdef ESP_PLATFORM
    struct showroom_snapshot *p =
        heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = calloc(1, sizeof(*p));
    }
    return p;
#else
    return calloc(1, sizeof(struct showroom_snapshot));
#endif
}

void showroom_snapshot_free(struct showroom_snapshot *snap)
{
    free(snap);
}
