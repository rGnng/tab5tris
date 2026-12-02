// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>
#include "esp_err.h"

namespace tab5tris {

struct GamepadReading {
    uint16_t vendor = 0;
    uint16_t product = 0;
    uint32_t reports = 0;
    int battery = -1;
    int8_t charging = -1;
    bool connected = false;
};

esp_err_t startGamepadDiagnostics();
GamepadReading readGamepad();

}
