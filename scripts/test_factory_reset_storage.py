#!/usr/bin/env python3
"""Host tests for the NVS factory-reset path."""

from __future__ import annotations

import unittest

from host_test_helper import ROOT, compile_and_run_c_test


STUB_HEADERS = {
    "esp_err.h": r"""
        #ifndef ESP_ERR_H
        #define ESP_ERR_H
        typedef int esp_err_t;
        #define ESP_OK 0
        #define ESP_ERR_INVALID_STATE 0x103
        #define ESP_ERR_NVS_NOT_INITIALIZED 0x1102
        #define ESP_ERR_NVS_NO_FREE_PAGES 0x110d
        #define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1110
        #define ESP_ERR_NVS_NOT_FOUND 0x1102
        #define ESP_ERROR_CHECK(x) do { (void)(x); } while (0)
        #endif
    """,
    "nvs.h": r"""
        #ifndef NVS_H
        #define NVS_H
        #include <stddef.h>
        #include "esp_err.h"
        typedef unsigned int nvs_handle_t;
        typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
        esp_err_t nvs_open(const char *, nvs_open_mode_t, nvs_handle_t *);
        esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
        esp_err_t nvs_commit(nvs_handle_t);
        void nvs_close(nvs_handle_t);
        esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
        #endif
    """,
    "nvs_flash.h": r"""
        #ifndef NVS_FLASH_H
        #define NVS_FLASH_H
        #include "esp_err.h"
        esp_err_t nvs_flash_init(void);
        esp_err_t nvs_flash_erase(void);
        esp_err_t nvs_flash_deinit(void);
        #endif
    """,
}


COMMON_STUBS = r"""
#include "nvs.h"
#include "nvs_flash.h"

int erase_calls;
int deinit_calls;
int open_calls;
esp_err_t erase_result;
esp_err_t deinit_result;

esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void)
{
    erase_calls++;
    if (erase_calls == 1) {
        return erase_result;
    }
    return ESP_OK;
}
esp_err_t nvs_flash_deinit(void)
{
    deinit_calls++;
    return deinit_result;
}
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out)
{
    (void)name;
    (void)mode;
    open_calls++;
    *out = 1;
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *d, size_t n)
{
    (void)h; (void)k; (void)d; (void)n;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *d, size_t *n)
{
    (void)h; (void)k; (void)d; (void)n;
    return ESP_OK;
}
"""


SUCCESS_HARNESS = COMMON_STUBS + r"""
#include <assert.h>
#include "storage_nvs.h"

int main(void)
{
    erase_result = ESP_OK;
    deinit_result = ESP_OK;
    char key[] = "key";
    char data = 0;
    size_t len = sizeof(data);

    assert(indicator_nvs_factory_reset() == ESP_OK);
    assert(erase_calls == 1);
    assert(deinit_calls == 0);
    assert(indicator_nvs_write(key, &data, sizeof(data)) ==
           ESP_ERR_INVALID_STATE);
    assert(indicator_nvs_read(key, &data, &len) == ESP_ERR_INVALID_STATE);
    assert(open_calls == 0);
    return 0;
}
"""


FALLBACK_HARNESS = COMMON_STUBS + r"""
#include <assert.h>
#include "storage_nvs.h"

int main(void)
{
    erase_result = ESP_ERR_NVS_NOT_INITIALIZED;
    deinit_result = ESP_OK;

    assert(indicator_nvs_factory_reset() == ESP_OK);
    assert(erase_calls == 2);
    assert(deinit_calls == 1);
    return 0;
}
"""


FAILURE_HARNESS = COMMON_STUBS + r"""
#include <assert.h>
#include "storage_nvs.h"

int main(void)
{
    erase_result = ESP_ERR_NVS_NOT_INITIALIZED;
    deinit_result = ESP_ERR_INVALID_STATE;
    char key[] = "key";
    char data = 0;

    assert(indicator_nvs_factory_reset() != ESP_OK);
    assert(erase_calls == 1);
    assert(deinit_calls == 1);
    assert(indicator_nvs_write(key, &data, sizeof(data)) == ESP_OK);
    assert(open_calls == 1);
    return 0;
}
"""


class FactoryResetStorageTests(unittest.TestCase):
    def _run(self, harness: str, name: str) -> None:
        compile_and_run_c_test(
            harness,
            sources=[ROOT / "main" / "storage" / "storage_nvs.c"],
            include_dirs=[ROOT / "main", ROOT / "main" / "storage"],
            stub_headers=STUB_HEADERS,
            timeout=2,
            binary_name=name,
        )

    def test_successful_erase_blocks_later_app_storage_access(self) -> None:
        self._run(SUCCESS_HARNESS, "nvs_factory_reset_success")

    def test_failed_erase_retries_after_explicit_deinit(self) -> None:
        self._run(FALLBACK_HARNESS, "nvs_factory_reset_fallback")

    def test_failed_reset_restores_storage_access(self) -> None:
        self._run(FAILURE_HARNESS, "nvs_factory_reset_failure")


if __name__ == "__main__":
    unittest.main(verbosity=2)
