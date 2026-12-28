#pragma once

namespace display {

// device setup. borderless: the game's fullscreen becomes a borderless window covering the
// monitor. presentInterval: d3d present interval to force, -1 = the game's.
void InitDevice(bool borderless, int presentInterval);

// ultrawide: the frame fills screens wider than 16:9 and the 3d view widens (hor+). the hud is
// kept 16:9; hudEdges moves its side elements to the screen edges and stretches overlays.
void InitUltrawide(bool hudEdges);

// true when the screen is wider than 16:9, i.e. the ultrawide path is what draws the frame
bool WideScreen();

} // namespace display
