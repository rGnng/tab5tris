// SPDX-License-Identifier: AGPL-3.0-only
#include "battery.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "bsp/m5stack_tab5.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace tab5tris {
namespace {
constexpr uint32_t unavailable = 0xff;
std::atomic<uint32_t> snapshot{unavailable};

esp_err_t readRegister(i2c_master_dev_handle_t meter, uint8_t reg, uint16_t& value)
{
    uint8_t bytes[2];
    const auto result = i2c_master_transmit_receive(meter, &reg, 1, bytes, sizeof(bytes), 25);
    if (result == ESP_OK) value = (bytes[0] << 8) | bytes[1];
    return result;
}

void monitorBattery(void*)
{
    i2c_master_dev_handle_t meter = nullptr;
    int consecutive = 0;
    auto previous = BatteryState::Idle;
    auto stable = previous;
    bool qualified = false;
    for (;;) {
        if (!meter) {
            const auto bus = bsp_i2c_get_handle();
            i2c_device_config_t config{};
            config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
            config.device_address = 0x41;
            config.scl_speed_hz = 100'000;
            if (bus) i2c_master_bus_add_device(bus, &config, &meter);
        }
        uint16_t mode = 0, voltage = 0, shunt = 0;
        const bool valid = meter && readRegister(meter, 0, mode) == ESP_OK && (mode & 7) == 7 &&
                           readRegister(meter, 2, voltage) == ESP_OK &&
                           readRegister(meter, 1, shunt) == ESP_OK;
        const int millivolts = voltage * 5 / 4;
        if (!valid || millivolts < 5000 || millivolts > 9000) {
            snapshot.store(unavailable, std::memory_order_relaxed);
            qualified = false;
            consecutive = 0;
        } else {
            // Negative shunt current flows into the pack. Ignore current
            // around zero and qualify transitions across successive reads.
            const int milliamps = static_cast<int16_t>(shunt) / 2;
            const auto state = milliamps < -20 ? BatteryState::Charging :
                               milliamps > 20 ? BatteryState::Discharging : BatteryState::Idle;
            if (state != previous) {
                previous = state;
                consecutive = 0;
            }
            if (consecutive < 4 && ++consecutive == 4) {
                stable = state;
                qualified = true;
            }
            if (qualified) {
                // Same 2S voltage estimate as M5Unified and mpdtab5.
                const int percent = std::clamp((millivolts - 6600) * 100 / 1600, 0, 100);
                const auto packed = uint32_t(percent) | (uint32_t(stable) << 8) | (uint32_t(millivolts) << 16);
                const auto prior = snapshot.exchange(packed, std::memory_order_relaxed);
                if (prior == unavailable || ((prior ^ packed) & 0xff00)) {
                    ESP_LOGI("tab5_battery", "%s, %d mV, %d mA",
                             stable == BatteryState::Charging ? "Charging" :
                             stable == BatteryState::Discharging ? "Discharging" : "Idle",
                             millivolts, milliamps);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
}

void startBatteryMonitor()
{
    if (xTaskCreatePinnedToCore(monitorBattery, "tab5_battery", 2048, nullptr, 2, nullptr, 0) != pdPASS)
        ESP_LOGW("tab5_battery", "Unable to start battery monitor");
}

BatteryReading tabletBattery()
{
    const auto packed = snapshot.load(std::memory_order_relaxed);
    if (packed == unavailable) return {};
    return {int(packed & 0xff), static_cast<BatteryState>((packed >> 8) & 0xff), int(packed >> 16)};
}

}
