// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include "tab5_settings.hpp"
#include "nvs.h"

#include <cassert>
#include <string_view>

namespace {
uint32_t stored;
uint32_t pending;
int commits;
bool exists;
bool failCommit;
}

esp_err_t nvs_open(const char* name, int, nvs_handle_t* handle)
{
    assert(std::string_view(name) == "apotris_tab5");
    *handle = 1;
    return ESP_OK;
}

esp_err_t nvs_get_u32(nvs_handle_t, const char* key, uint32_t* value)
{
    assert(std::string_view(key) == "soft_dip");
    *value = stored;
    return exists ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_set_u32(nvs_handle_t, const char* key, uint32_t value)
{
    assert(std::string_view(key) == "soft_dip");
    pending = value;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t)
{
    if (failCommit) return -1;
    ++commits;
    stored = pending;
    exists = true;
    return ESP_OK;
}

void nvs_close(nvs_handle_t) {}

int main()
{
    using namespace tab5tris;
    const auto defaults = loadTab5Settings();
    assert(defaults.demoDelaySeconds == 10 && defaults.demoSoundLevel == 0);
    assert(defaults.rotateDisplay && defaults.usbCompatibility && defaults.chargeEnabled);
    assert(!defaults.showFps && !defaults.skipHighScoreName);

    // Old record with automatic startup disabled and a percentage-based demo volume.
    exists = true;
    stored = 44u | (20u << 10) | (1u << 19);
    auto settings = loadTab5Settings();
    assert(settings.demoDelaySeconds == 44 && settings.demoSoundLevel == 2);
    assert(!settings.rotateDisplay && !settings.usbCompatibility && settings.showFps);
    assert(settings.chargeEnabled && !settings.skipHighScoreName);
    assert(saveTab5Settings(settings) == ESP_OK && commits == 0);

    settings.demoDelaySeconds = 0;
    settings.demoSoundLevel = 9;
    settings.rotateDisplay = true;
    settings.usbCompatibility = true;
    settings.showFps = false;
    settings.chargeEnabled = false;
    settings.skipHighScoreName = true;
    failCommit = true;
    assert(saveTab5Settings(settings) != ESP_OK && commits == 0);
    failCommit = false;
    assert(saveTab5Settings(settings) == ESP_OK && commits == 1);
    assert(((stored >> 10) & 127u) == 100);
    const auto saved = loadTab5Settings();
    assert(saved.demoDelaySeconds == 0 && saved.demoSoundLevel == 9);
    assert(saved.rotateDisplay && saved.usbCompatibility && !saved.showFps);
    assert(!saved.chargeEnabled && saved.skipHighScoreName);
    assert(saveTab5Settings(saved) == ESP_OK && commits == 1);

    stored = 1023u;
    assert(loadTab5Settings().demoDelaySeconds == defaults.demoDelaySeconds);
}
