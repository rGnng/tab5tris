// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
using esp_err_t = int;
inline constexpr int ESP_OK = 0;
inline const char* esp_err_to_name(esp_err_t) { return "stub"; }
