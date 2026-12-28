#pragma once
#include <windows.h>

// MGRRFix.ini next to the asi. written with the defaults when it does not exist.
namespace config {

struct Settings {
    int frameRate = 0;        // 0 = monitor refresh rate, 60 = stock
    bool borderless = true;   // fullscreen becomes a borderless window
    bool ultrawide = true;    // no pillarbox, hor+ 3d, hud kept at 16:9
    bool hudEdges = true;     // with ultrawide: hud at the screen edges, overlays full screen
    bool resolutionList = true; // the resolution row lists every display mode
    int resolutionW = 0;      // mode of the 1920x1080 slot: 0 = desktop size
    int resolutionH = 0;
    bool sdlInput = true;
    bool mouseLook = true;    // the camera turns by mouse movement, not an emulated stick
    float mouseSensitivity = 1.0f;
    bool skipIntro = false;   // boot logos skipped
    bool fasterMenus = true;  // menu animations at twice the speed
    bool barriersAtResults = true; // battle barriers drop when the result appears
    bool arWhileSprinting = true; // ar mode is not switched off by sprinting
    bool retryRank = true;    // death retries reset the battle record like a checkpoint restart
    bool fixWigB = true;      // infinite wig b fix from silentpatch
    bool trace = false;       // undocumented: player trace, see trace.h
    char traceScript[260] = "";
    bool log = false;
};

const Settings& Load(HMODULE self);

// remembers the mode picked in the menu
void SaveResolution(int w, int h);

} // namespace config
