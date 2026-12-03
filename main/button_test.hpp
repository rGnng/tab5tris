// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>

#include "esp_err.h"

namespace tab5tris {

class Display;
struct ButtonTestOverlay {
    bool (*update)(int64_t now, int controllerPercent);
    void (*draw)();
};

esp_err_t runButtonTest(Display& display, const ButtonTestOverlay& overlay);

}
