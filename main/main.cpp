// SPDX-License-Identifier: AGPL-3.0-only
#include "bsp/m5stack_tab5.h"
#include "display.hpp"
#include "driver/i2c_master.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "usb_input.hpp"

namespace tab5tris { esp_err_t runApotris(Display& display); }

namespace tab5tris {
namespace {
constexpr auto tag = "tab5tris";

int readBatteryMv()
{
    const auto bus = bsp_i2c_get_handle();
    if (!bus) {
        return -1;
    }
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = 0x41;
    config.scl_speed_hz = 100'000;
    i2c_master_dev_handle_t meter = nullptr;
    if (i2c_master_bus_add_device(bus, &config, &meter) != ESP_OK) {
        return -1;
    }
    const uint8_t reg = 2;
    uint8_t value[2]{};
    const auto result = i2c_master_transmit_receive(meter, &reg, 1, value, sizeof(value), 25);
    i2c_master_bus_rm_device(meter);
    return result == ESP_OK ? ((value[0] << 8) | value[1]) * 5 / 4 : -1;
}

esp_err_t run()
{
    static Display display;
    const auto result = display.start();
    if (result != ESP_OK) {
        return result;
    }

    const auto usb = startUsbInput();
    if (usb != ESP_OK) {
        ESP_LOGW(tag, "USB-A host init failed (%s)", esp_err_to_name(usb));
    }

    const int batteryMv = readBatteryMv();
    if (batteryMv >= 0) {
        ESP_LOGI(tag, "Tab5 battery %d mV", batteryMv);
    } else {
        ESP_LOGI(tag, "Tab5 battery reading unavailable");
    }

    return runApotris(display);
}
}
}

extern "C" void app_main()
{
    ESP_LOGI("tab5tris", "Tab5tris %s / native Apotris / rotation %d",
             esp_app_get_description()->version, tab5tris::displayRotation);
    const esp_err_t result = tab5tris::run();
    ESP_LOGE("tab5tris", "Stopped: %s", esp_err_to_name(result));
}
