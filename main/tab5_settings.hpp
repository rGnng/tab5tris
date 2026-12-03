// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "esp_err.h"
#include "sdkconfig.h"

namespace tab5tris {

struct Tab5Settings {
    static constexpr int defaultDelaySeconds = 10;
    static constexpr int maxDelaySeconds = 999;

    int demoDelaySeconds = defaultDelaySeconds;
    int demoSoundLevel = 0;
#ifdef CONFIG_TAB5TRIS_ROTATION_180
    bool rotateDisplay = true;
#else
    bool rotateDisplay = false;
#endif
#ifdef CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED
    bool usbCompatibility = true;
#else
    bool usbCompatibility = false;
#endif
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    bool showFps = true;
#else
    bool showFps = false;
#endif
    bool chargeEnabled = true;
    bool skipHighScoreName = false;
};

Tab5Settings loadTab5Settings();
esp_err_t saveTab5Settings(const Tab5Settings& settings);

}
