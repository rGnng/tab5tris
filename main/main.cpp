// SPDX-License-Identifier: AGPL-3.0-only
#include "battery.hpp"
#include "board_power.hpp"
#include "display.hpp"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "tab5_audio.hpp"
#include "tab5_settings.hpp"
#include "usb_input.hpp"

namespace tab5tris {
void loadApotrisPreferences();
esp_err_t runApotris(Display& display, const Tab5Settings& settings);
}

namespace {
constexpr auto tag = "tab5tris";

esp_err_t run()
{
    using namespace tab5tris;
    const auto settings = loadTab5Settings();
    loadApotrisPreferences();
    displayRotation = settings.rotateDisplay ? 180 : 0;
    ESP_LOGI(tag, "Tab5tris %s / native Apotris / rotation %d",
             esp_app_get_description()->version, displayRotation);
    static Display display;
    const auto result = display.start();
    if (result != ESP_OK) return result;
    setBatteryCharging(settings.chargeEnabled);
    startBatteryMonitor();
    startAudio();
    const auto usb = startUsbInput(settings.usbCompatibility);
    if (usb != ESP_OK) ESP_LOGW(tag, "USB input unavailable: %s", esp_err_to_name(usb));
    return runApotris(display, settings);
}
}

extern "C" void app_main()
{
    const esp_err_t result = run();
    ESP_LOGE(tag, "Stopped: %s", esp_err_to_name(result));
}
