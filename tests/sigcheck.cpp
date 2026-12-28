// offline check: maps the game exe as an image (relocations applied, no code run) and resolves
// every code site against it, the same way the plugin does at runtime.
//   sigcheck.exe "<game dir>\METAL GEAR RISING REVENGEANCE.exe"
#include "game.h"

#include <windows.h>
#include <cstdio>

namespace fixlog {
void Init(HMODULE, bool) {}
void Write(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}
} // namespace fixlog

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        printf("usage: sigcheck <game exe>\n");
        return 2;
    }
    HMODULE m = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) {
        printf("could not map %ls (%lu)\n", argv[1], GetLastError());
        return 2;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(m);
    const int found = game::Resolve(base);
    printf("mapped at %p, %d/%d sites match\n", m, found, static_cast<int>(game::SiteCount));
    for (int i = 0; i < game::SiteCount; ++i) {
        const auto s = static_cast<game::Site>(i);
        printf("  %-14s %s\n", game::Name(s), game::At(s) ? "ok" : "MISSING");
    }

    // globals must land inside the image and agree with the static analysis
    const auto& v = game::Vars();
    const struct {
        const char* name;
        const void* p;
        uint32_t rva;
    } globals[] = {
        {"renderWidth", v.renderWidth, 0x1B206DC},  {"renderHeight", v.renderHeight, 0x1B206E0},
        {"limiterMode", v.limiterMode, 0x1B206D0},  {"windowed", v.windowed, 0x14CE9BC},
        {"renderFlags", v.renderFlags, 0x17EA084},  {"displayInfo", v.displayInfo, 0x1B20668},
        {"internalTarget", v.internalTarget, 0x17E1E70}, {"cursorX", v.cursorX, 0x177B7A8},
        {"cursorY", v.cursorY, 0x177B7AC},          {"cameraAspect", v.cameraAspect, 0x12C3078},
        {"resolutionW", v.resolutionW, 0x12EBF20},  {"resolutionH", v.resolutionH, 0x12EBF1C},
    };
    int bad = game::SiteCount - found;
    for (const auto& g : globals) {
        const uint32_t rva = g.p ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g.p) - base) : 0;
        const bool ok = rva == g.rva;
        bad += !ok;
        printf("  %-14s +0x%07X %s\n", g.name, rva, ok ? "ok" : "WRONG");
    }
    printf("aspect constant %.6f, resolution entry %.0fx%.0f\n", v.cameraAspect ? *v.cameraAspect : 0.0f,
           v.resolutionW ? *v.resolutionW : 0.0f, v.resolutionH ? *v.resolutionH : 0.0f);
    printf(bad ? "FAIL\n" : "PASS\n");
    return bad ? 1 : 0;
}
