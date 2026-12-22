#include "storage_nvs.h"
#include "nvs.h"
#include "nvs_flash.h"

#define STORAGE_NAMESPACE "indicator"

static volatile bool s_factory_reset_in_progress;

int indicator_nvs_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    return ret;
}

esp_err_t indicator_nvs_write(char *p_key, void *p_data, size_t len) {
    if (s_factory_reset_in_progress) return ESP_ERR_INVALID_STATE;

    nvs_handle_t my_handle;
    esp_err_t err;

    err = nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &my_handle);
    if (err != ESP_OK) return err;

    err = nvs_set_blob(my_handle, p_key, p_data, len);
    if (err == ESP_OK) err = nvs_commit(my_handle);

    nvs_close(my_handle);
    return err;
}

esp_err_t indicator_nvs_read(char *p_key, void *p_data, size_t *p_len) {
    if (s_factory_reset_in_progress) return ESP_ERR_INVALID_STATE;

    nvs_handle_t my_handle;
    esp_err_t err;

    err = nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &my_handle);
    if (err != ESP_OK) return err;

    err = nvs_get_blob(my_handle, p_key, p_data, p_len);

    nvs_close(my_handle);
    return err;
}

esp_err_t indicator_nvs_factory_reset(void) {
    s_factory_reset_in_progress = true;

    esp_err_t err = nvs_flash_erase();
    if (err != ESP_OK) {
        esp_err_t deinit_err = nvs_flash_deinit();
        if (deinit_err == ESP_OK ||
            deinit_err == ESP_ERR_NVS_NOT_INITIALIZED) {
            err = nvs_flash_erase();
        }
    }

    if (err != ESP_OK) {
        s_factory_reset_in_progress = false;
    }
    return err;
}
