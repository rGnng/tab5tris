// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include "battery.hpp"
#include "driver/i2c_master.h"
#include <cassert>
#include <cstdio>
using namespace tab5tris;
using State = BatteryState;
struct Sample { int mv, ma, mode, percent; State state; };
constexpr Sample samples[]{
    {1110, -300, 7, -1, State::Idle},
    {7400, -120, 7, -1, State::Idle},
    {7400, -120, 7, -1, State::Idle},
    {7400, -120, 7, -1, State::Idle},
    {7400, -120, 7, 50, State::Charging},
    {7400, 10, 7, 50, State::Charging},
    {7400, -100, 7, 50, State::Charging},
    {7400, 0, 7, 50, State::Charging},
    {7400, 0, 7, 50, State::Charging},
    {7400, 0, 7, 50, State::Charging},
    {7400, 0, 7, 50, State::Idle},
    {8200, 0, 7, 100, State::Idle},
    {8200, 0, 0, -1, State::Idle},
    {6000, 210, 7, -1, State::Idle},
    {6000, 210, 7, -1, State::Idle},
    {6000, 210, 7, -1, State::Idle},
    {6000, 210, 7, 0, State::Discharging},
    {1120, -190, 7, -1, State::Idle},
};
size_t index;
struct Finished {};
i2c_master_bus_handle_t bsp_i2c_get_handle() { return reinterpret_cast<void*>(1); }
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t* config, i2c_master_dev_handle_t* dev) {
    assert(config->device_address == 0x41);
    *dev = bus;
    return ESP_OK;
}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t, const uint8_t* reg, size_t, uint8_t* bytes, size_t, int) {
    const auto sample = samples[index];
    const uint16_t raw = *reg == 0 ? sample.mode : *reg == 2 ? sample.mv * 4 / 5 : uint16_t(sample.ma * 2);
    bytes[0] = raw >> 8;
    bytes[1] = raw & 0xff;
    return ESP_OK;
}
void vTaskDelay(int ticks) {
    assert(ticks == 1000);
    const auto expected = samples[index];
    const auto actual = tabletBattery();
    assert(actual.percent == expected.percent);
    assert(actual.state == expected.state);
    assert(actual.millivolts == (expected.percent < 0 ? -1 : expected.mv));
    if (++index == sizeof(samples) / sizeof(samples[0])) throw Finished{};
}
int xTaskCreatePinnedToCore(void (*task)(void*), const char*, int, void*, int, void*, int) {
    try { task(nullptr); } catch (const Finished&) {}
    return 1;
}
int main() {
    startBatteryMonitor();
    printf("%zu INA226 snapshots passed, including absence, charging polarity, idle, and ADC shutdown\n", index);
}
