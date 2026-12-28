#pragma once

// any display mode in the graphics menu, like the Shield / GRID build: the resolution row cycles
// through every mode the monitor reports instead of the six hardcoded ones. the pick renders
// through the first resolution slot and is remembered in the ini (w, h).
namespace resmenu {

// startW/startH: the mode the first slot starts at (from the ini, 0 = desktop).
// menu: list every mode in the resolution row. anyAspect: list modes of every aspect ratio
// (needs the ultrawide path); otherwise the modes of the desktop's aspect, e.g. 16:10.
void Init(int startW, int startH, bool menu, bool anyAspect);

} // namespace resmenu
