// SPDX-License-Identifier: AGPL-3.0-only
#include "game_settings.hpp"

#include <cstring>
#include <type_traits>

#include "save.h"
#include "esp_log.h"
#include "nvs.h"

namespace tab5tris {
namespace {
constexpr auto tag = "apotris";
constexpr auto preferencesNamespace = "apotris_tab5";
constexpr auto settingsKey = "game_settings";
// Increment the version when the persisted layout changes.
constexpr uint32_t settingsVersion = 1;

struct GameSettings {
    uint32_t version;
    Settings options;
    decltype(Save::customSkins) skins;
    decltype(Save::customPalettes) palettes;
};

static_assert(std::is_trivially_copyable_v<GameSettings>);
}

void loadGameSettings(Save& save, bool importLegacy)
{
    GameSettings record{};
    size_t size = sizeof(record);
    nvs_handle_t prefs;
    auto result = nvs_open(preferencesNamespace, NVS_READONLY, &prefs);
    if (result == ESP_OK) {
        result = nvs_get_blob(prefs, settingsKey, &record, &size);
        nvs_close(prefs);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        if (importLegacy && saveGameSettings(save))
            ESP_LOGI(tag, "Imported Apotris settings from microSD to NVS");
        return;
    }
    if (result != ESP_OK || size != sizeof(record) || record.version != settingsVersion) {
        ESP_LOGW(tag, "Couldn't load Apotris settings from NVS (%s, size %u, version %lu)",
                 esp_err_to_name(result), unsigned(size), static_cast<unsigned long>(record.version));
        return;
    }

    std::memcpy(&save.settings, &record.options, sizeof(record.options));
    std::memcpy(save.customSkins, record.skins, sizeof(record.skins));
    std::memcpy(save.customPalettes, record.palettes, sizeof(record.palettes));
    ESP_LOGI(tag, "Loaded Apotris settings from NVS");
}

bool saveGameSettings(const Save& save)
{
    GameSettings record{};
    record.version = settingsVersion;
    std::memcpy(&record.options, &save.settings, sizeof(record.options));
    std::memcpy(record.skins, save.customSkins, sizeof(record.skins));
    std::memcpy(record.palettes, save.customPalettes, sizeof(record.palettes));

    nvs_handle_t prefs;
    auto result = nvs_open(preferencesNamespace, NVS_READWRITE, &prefs);
    if (result == ESP_OK) {
        result = nvs_set_blob(prefs, settingsKey, &record, sizeof(record));
        if (result == ESP_OK) result = nvs_commit(prefs);
        nvs_close(prefs);
    }
    if (result != ESP_OK)
        ESP_LOGW(tag, "Couldn't save Apotris settings to NVS: %s", esp_err_to_name(result));
    return result == ESP_OK;
}

}
