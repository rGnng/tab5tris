// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace tab5tris {

enum class BootCue { Click, Confirm, Back };
void startAudio();
void playBootCue(BootCue cue);

}
