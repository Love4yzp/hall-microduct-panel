#include "i18n_model.h"

#include "showroom_store.h"
#include "view_data_types.h"
#include "view_event.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage_nvs.h"
#define I18N_NVS_KEY "lang"
static const char *TAG = "i18n";
#endif

#define LANG_PUBLISH_ATTEMPTS 20

static bool s_initialized = false;
static bool s_subscribed = false;

static enum app_lang load_stored_lang(void)
{
#ifdef ESP_PLATFORM
    uint8_t raw = 0;
    size_t len = sizeof(raw);
    esp_err_t err = indicator_nvs_read((char *)I18N_NVS_KEY, &raw, &len);
    enum app_lang lang = i18n_decode_stored(&raw, len, err == ESP_OK);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "lang read failed (err=%d); defaulting to zh", (int)err);
    } else if (err == ESP_OK && (len != 1 || raw >= (uint8_t)APP_LANG_COUNT)) {
        ESP_LOGW(TAG, "invalid stored lang (len=%u val=%u); defaulting to zh",
                 (unsigned)len, (unsigned)raw);
    }
    return lang;
#else
    return i18n_get_lang();
#endif
}

static void save_stored_lang(enum app_lang lang)
{
#ifdef ESP_PLATFORM
    uint8_t raw = (uint8_t)lang;
    esp_err_t err = indicator_nvs_write((char *)I18N_NVS_KEY, &raw, sizeof(raw));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "lang write failed (err=%d)", (int)err);
    }
#else
    (void)lang;
#endif
}

bool i18n_model_is_switch_blocked(void)
{
    struct showroom_snapshot *snap = showroom_snapshot_alloc();
    if (snap == NULL) {
        return false;
    }
    bool blocked = false;
    if (showroom_store_get_snapshot(snap) && snap->has_state) {
        blocked = (snap->state == SHOWROOM_STATE_RUNNING ||
                   snap->state == SHOWROOM_STATE_ABORTING);
    }
    showroom_snapshot_free(snap);
    return blocked;
}

static void publish_lang(enum app_lang lang)
{
    uint8_t payload = (uint8_t)lang;
    view_event_delivery_t d = view_event_publish_state(
        VIEW_EVENT_LANG_CHANGED, &payload, sizeof(payload));
    /*
     * State events are dropped, not queued, while another task holds the event
     * lock. Nothing republishes the language later, so retry here: a lost event
     * would leave every page in the previous language.
     */
    for (int i = 1; i < LANG_PUBLISH_ATTEMPTS && d == VIEW_EVENT_DELIVERY_DROPPED; i++) {
#ifdef ESP_PLATFORM
        vTaskDelay(pdMS_TO_TICKS(10));
#endif
        d = view_event_publish_state(
            VIEW_EVENT_LANG_CHANGED, &payload, sizeof(payload));
    }
#ifdef ESP_PLATFORM
    if (d != VIEW_EVENT_DELIVERY_ENQUEUED && d != VIEW_EVENT_DELIVERY_COALESCED) {
        ESP_LOGW(TAG, "lang state publish failed (delivery=%d)", (int)d);
    }
#else
    (void)d;
#endif
}

static void on_lang_set(
    void *ctx, enum view_event_id id, const void *event_data)
{
    (void)ctx;
    if (id != VIEW_EVENT_LANG_SET || event_data == NULL) {
        return;
    }
    uint8_t raw = *(const uint8_t *)event_data;
    if (raw >= (uint8_t)APP_LANG_COUNT) {
        return;
    }
    if (i18n_model_is_switch_blocked()) {
#ifdef ESP_PLATFORM
        ESP_LOGI(TAG, "ignoring lang switch during check");
#endif
        return;
    }
    enum app_lang lang = (enum app_lang)raw;
    if (lang == i18n_get_lang()) {
        /* Selecting the active language again redraws views that missed the event. */
        publish_lang(lang);
        return;
    }
    if (!i18n_set_lang(lang)) {
        return;
    }
    save_stored_lang(lang);
    publish_lang(lang);
}

void i18n_model_set_initial(enum app_lang lang)
{
    (void)i18n_set_lang(lang);
}

void i18n_model_init(void)
{
    if (!s_initialized) {
        enum app_lang lang = load_stored_lang();
        (void)i18n_set_lang(lang);
        s_initialized = true;
    }
    if (!s_subscribed) {
        (void)view_event_subscribe(VIEW_EVENT_LANG_SET, on_lang_set, NULL);
        s_subscribed = true;
    }
    publish_lang(i18n_get_lang());
}
