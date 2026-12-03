// SPDX-License-Identifier: AGPL-3.0-only
#include "tab5_settings.hpp"
#include "setting_levels.hpp"

#include <cstdint>

#include "nvs.h"
#include "nvs_flash.h"

namespace tab5tris {
namespace {
constexpr auto preferences = "apotris_tab5";
// Keep existing settings across firmware updates and reserve bit 20 for old firmware.
constexpr auto settingsKey = "soft_dip";
uint32_t savedSettings;

uint32_t encode(const Tab5Settings& settings)
{
    // Store the volume as 0–100 so the packed NVS record stays compatible.
    return uint32_t(settings.demoDelaySeconds) | (uint32_t(percentForLevel(settings.demoSoundLevel)) << 10) |
           (uint32_t(settings.rotateDisplay) << 17) | (uint32_t(settings.usbCompatibility) << 18) |
           (uint32_t(settings.showFps) << 19) | (1u << 20) |
           (uint32_t(!settings.chargeEnabled) << 21) | (uint32_t(settings.skipHighScoreName) << 22);
}

esp_err_t writeSettings(uint32_t packed)
{
    nvs_handle_t handle;
    auto result = nvs_open(preferences, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_set_u32(handle, settingsKey, packed);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

}

Tab5Settings loadTab5Settings()
{
    Tab5Settings settings;
    savedSettings = encode(settings);
    if (nvs_flash_init() != ESP_OK) return settings;
    nvs_handle_t handle;
    if (nvs_open(preferences, NVS_READONLY, &handle) != ESP_OK) return settings;
    uint32_t packed = 0;
    const auto err = nvs_get_u32(handle, settingsKey, &packed);
    nvs_close(handle);
    const int seconds = packed & 1023;
    const int volume = (packed >> 10) & 127;
    if (err == ESP_OK && !(packed >> 23) && seconds <= Tab5Settings::maxDelaySeconds && volume <= 100) {
        settings.demoDelaySeconds = seconds;
        settings.demoSoundLevel = levelForPercent(volume);
        settings.rotateDisplay = packed & (1u << 17);
        settings.usbCompatibility = packed & (1u << 18);
        settings.showFps = packed & (1u << 19);
        // Older records have this bit clear and use the enabled default.
        settings.chargeEnabled = !(packed & (1u << 21));
        settings.skipHighScoreName = packed & (1u << 22);
    }
    savedSettings = encode(settings);
    return settings;
}

esp_err_t saveTab5Settings(const Tab5Settings& settings)
{
    const auto packed = encode(settings);
    if (packed == savedSettings) return ESP_OK;
    const auto result = writeSettings(packed);
    if (result == ESP_OK) savedSettings = packed;
    return result;
}

}
