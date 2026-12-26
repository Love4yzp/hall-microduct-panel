#include "esp_event.h"
#include "mqtt.h"
#include "nvs.h"

esp_event_base_t const HA_CFG_EVENT_BASE = "ha_cfg";
esp_event_loop_handle_t ha_cfg_event_handle = NULL;
instance_mqtt mqtt_ha_instance = {0};

int indicator_nvs_init(void) { return 0; }
esp_err_t indicator_nvs_write(char *p_key, void *p_data, size_t len)
{ (void)p_key; (void)p_data; (void)len; return ESP_OK; }
esp_err_t indicator_nvs_read(char *p_key, void *p_data, size_t *p_len)
{ (void)p_key; (void)p_data; (void)p_len; return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t indicator_nvs_factory_reset(void) { return ESP_OK; }
