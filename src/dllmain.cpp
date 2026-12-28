#include <windows.h>

#include "config.h"
#include "crashfix.h"
#include "display.h"
#include "framerate.h"
#include "trace.h"
#include "game.h"
#include "input.h"
#include "resmenu.h"
#include "log.h"
#include "mouselook.h"

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        const config::Settings& cfg = config::Load(module);
        fixlog::Init(module, cfg.log);
        LOGF("=== MGRRFix ===");
        LOGF("[ini] FrameRate=%d Borderless=%d Ultrawide=%d HudEdges=%d ResolutionList=%d Resolution=%dx%d SDLInput=%d",
             cfg.frameRate, cfg.borderless, cfg.ultrawide, cfg.hudEdges, cfg.resolutionList, cfg.resolutionW, cfg.resolutionH,
             cfg.sdlInput);

        const int found = game::Resolve(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
        LOGF("[game] %d/%d code sites match", found, static_cast<int>(game::SiteCount));

        crashfix::Init(cfg.fixWigB, cfg.retryRank, cfg.arWhileSprinting, cfg.barriersAtResults);
        framerate::SetMenuSpeed(cfg.fasterMenus ? 2.0f : 1.0f);
        const int interval = framerate::Init(cfg.frameRate, cfg.skipIntro);
        framerate::SkipResultsOnLeave(cfg.barriersAtResults);
        trace::Init(cfg.trace, cfg.traceScript);
        display::InitDevice(cfg.borderless, interval);
        if (cfg.ultrawide)
            display::InitUltrawide(cfg.hudEdges);
        resmenu::Init(cfg.resolutionW, cfg.resolutionH, cfg.resolutionList,
                      cfg.ultrawide && display::WideScreen());
        if (cfg.sdlInput)
            input::Init();
        if (cfg.mouseLook)
            mouselook::Init(cfg.mouseSensitivity);
    }
    return TRUE;
}
