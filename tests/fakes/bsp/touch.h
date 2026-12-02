// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "esp_err.h"
#include <cstdint>
struct StubTouch { int io; };
using esp_lcd_touch_handle_t = StubTouch*;
struct esp_lcd_touch_point_data_t { uint16_t x, y; };
esp_err_t bsp_touch_new(const void*, esp_lcd_touch_handle_t*);
esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t);
esp_err_t esp_lcd_panel_io_del(int);
esp_err_t esp_lcd_touch_read_data(esp_lcd_touch_handle_t);
esp_err_t esp_lcd_touch_get_data(esp_lcd_touch_handle_t, esp_lcd_touch_point_data_t*, uint8_t*, uint8_t);
