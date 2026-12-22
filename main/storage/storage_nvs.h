#ifndef STORAGE_NVS_H
#define STORAGE_NVS_H

#include "view_data.h"
#include <esp_err.h>
#include <nvs.h>

#ifdef __cplusplus
extern "C" {
#endif

int indicator_nvs_init(void);
esp_err_t indicator_nvs_write(char *p_key, void *p_data, size_t len);
esp_err_t indicator_nvs_read(char *p_key, void *p_data, size_t *p_len);
esp_err_t indicator_nvs_factory_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* STORAGE_NVS_H */
