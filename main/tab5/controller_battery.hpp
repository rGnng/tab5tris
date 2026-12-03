// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace tab5tris {

inline constexpr int controllerBatterySegments = 4;
inline constexpr char filledBatterySegment = '\x1e';
inline constexpr char emptyBatterySegment = '\x1f';

constexpr int controllerBatteryBars(int percent)
{
    return percent < 0 || percent > 100 ? -1 : (percent + 24) / 25;
}

}
