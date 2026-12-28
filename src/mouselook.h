#pragma once

// keyboard and mouse: the camera turns by the mouse's own movement (directinput counts times a
// fixed angle) instead of the game's emulated right stick with its deadzone, curve and speed cap.
// the in-game camera speed setting still applies; sensitivity multiplies on top.
namespace mouselook {

void Init(float sensitivity);

} // namespace mouselook
