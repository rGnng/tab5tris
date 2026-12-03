// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdint.h>
using nvs_handle_t = int;
inline constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
inline constexpr int ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110c;
esp_err_t nvs_open(const char*, int, nvs_handle_t*);
esp_err_t nvs_set_u32(nvs_handle_t, const char*, uint32_t);
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t);
esp_err_t nvs_commit(nvs_handle_t);
esp_err_t nvs_get_u32(nvs_handle_t, const char*, uint32_t*);
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, size_t*);
void nvs_close(nvs_handle_t);
