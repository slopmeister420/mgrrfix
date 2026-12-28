#pragma once

namespace framerate {

// rate: frames per second, 0 = vsync at the monitor's refresh rate. 60 leaves the game stock.
// skipIntro: the boot logos are skipped. returns the d3d present interval the device should use,
// or -1 to keep the game's. in-game cutscenes (30 fps at stock) take the rate too.
int Init(int rate, bool skipIntro);

// menu screens run speed times as fast while shown (needs a frame rate other than 60). call
// before Init
void SetMenuSpeed(float speed);

// on: walking through where a battle barrier stood skips the battle result
void SkipResultsOnLeave(bool on);

// the camera turn speed setting (x or y getter) as the game computes it, without frame pacing
double CameraSpeed(bool x);

// called with the player before every run of the player input routine (installs the input hooks if needed)
void SetInputObserver(void (*observer)(int*));

} // namespace framerate
