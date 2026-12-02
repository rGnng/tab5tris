// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace tab5tris {

enum class BatteryState { Idle, Charging, Discharging };

struct BatteryReading {
    int percent = -1;
    BatteryState state = BatteryState::Idle;
    int millivolts = -1;
};

void startBatteryMonitor();
BatteryReading tabletBattery();

}
