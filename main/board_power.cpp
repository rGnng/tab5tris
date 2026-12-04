// SPDX-License-Identifier: AGPL-3.0-only
#include "board_power.hpp"

#include "bsp/m5stack_tab5.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace tab5tris {
namespace {
constexpr auto tag = "tab5_power";
constexpr uint32_t chargeEnable = IO_EXPANDER_PIN_NUM_7;
constexpr uint32_t chargeStatus = IO_EXPANDER_PIN_NUM_6;
constexpr uint32_t normalCharge = IO_EXPANDER_PIN_NUM_5;
bool chargeRequested = false;
bool batteryProbeActive = false;

SemaphoreHandle_t powerLock()
{
    // USB VBUS and the charger share expander 0x44. Serialize its
    // register read-modify-write operations between the two users.
    static StaticSemaphore_t storage;
    static const auto lock = xSemaphoreCreateMutexStatic(&storage);
    return lock;
}

esp_err_t drive(esp_io_expander_handle_t io, uint32_t pin, bool high)
{
    esp_err_t result = esp_io_expander_set_dir(io, pin, IO_EXPANDER_OUTPUT);
    if (result == ESP_OK) result = esp_io_expander_set_level(io, pin, high);
    if (result == ESP_OK) result = esp_io_expander_set_output_mode(io, pin, IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
    return result;
}
}

esp_err_t setUsbAPower(bool enabled)
{
    const auto lock = powerLock();
    xSemaphoreTake(lock, portMAX_DELAY);
    const auto result = bsp_feature_enable(BSP_FEATURE_USB, enabled);
    xSemaphoreGive(lock);
    return result;
}

esp_err_t setBatteryCharging(bool enabled)
{
    const auto lock = powerLock();
    xSemaphoreTake(lock, portMAX_DELAY);
    const auto io = bsp_io_expander1_init();
    // Set the current with the charger off. A high latch alone leaves
    // the pins high-impedance until their push-pull drivers are enabled.
    auto result = io ? drive(io, chargeEnable, false) : ESP_ERR_INVALID_STATE;
    if (result == ESP_OK) result = esp_io_expander_set_dir(io, chargeStatus, IO_EXPANDER_INPUT);
    if (result == ESP_OK) result = drive(io, normalCharge, true);
    if (result == ESP_OK && enabled && !batteryProbeActive)
        result = esp_io_expander_set_level(io, chargeEnable, 1);
    if (result == ESP_OK) chargeRequested = enabled;
    xSemaphoreGive(lock);
    if (result == ESP_OK)
        ESP_LOGI(tag, "Battery charger %s%s", enabled ? "enabled" : "disabled", enabled ? " (500 mA mode)" : "");
    else
        ESP_LOGW(tag, "Set battery charger: %s", esp_err_to_name(result));
    return result;
}

esp_err_t setBatteryProbeActive(bool active)
{
    const auto lock = powerLock();
    xSemaphoreTake(lock, portMAX_DELAY);
    const auto io = bsp_io_expander1_init();
    const auto result = io ? esp_io_expander_set_level(io, chargeEnable, chargeRequested && !active)
                           : ESP_ERR_INVALID_STATE;
    if (result == ESP_OK) batteryProbeActive = active;
    xSemaphoreGive(lock);
    return result;
}

}
