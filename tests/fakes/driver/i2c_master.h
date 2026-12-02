// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
using i2c_master_dev_handle_t = void*;
using i2c_master_bus_handle_t = void*;
inline constexpr int I2C_ADDR_BIT_LEN_7 = 0;
struct i2c_device_config_t { int dev_addr_length, device_address, scl_speed_hz; };
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t, const i2c_device_config_t*, i2c_master_dev_handle_t*);
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t, const uint8_t*, size_t, uint8_t*, size_t, int);
