#pragma once
#include <cstdint>

// code sites in METAL GEAR RISING REVENGEANCE.exe (Steam, Jan 2014 build). each one is
// checked against its expected bytes before use; a mismatch disables what depends on it.
namespace game {

enum Site {
#define SITE(name, rva, len, bytes, mask) name,
#include "addresses.inc"
#undef SITE
    SiteCount
};

// verifies every site against the module at base. returns how many matched.
int Resolve(uintptr_t base);

// address of a site, or 0 when its bytes did not match
uintptr_t At(Site s);
const char* Name(Site s);

// absolute address operand of an instruction at site+offset (already relocated)
uintptr_t Operand(Site s, uint32_t offset);

// game globals, read from verified instructions. 0 when unavailable.
struct Globals {
    int* renderWidth = nullptr;  // internal render target size
    int* renderHeight = nullptr;
    int* limiterMode = nullptr;  // 1 = 30 fps scene, 0 = 60
    int* windowed = nullptr;     // the game's own windowed flag
    uint32_t* renderFlags = nullptr; // bit 0x100: scaled copy to the backbuffer is on
    uint32_t* uiFlags = nullptr;     // bit 0x4000: fixed 30 fps mode (menus double their steps)
    uint8_t* displayInfo = nullptr;  // backbuffer size at +0x48/+0x4c
    void* internalTarget = nullptr;  // render target holding the finished frame
    float* cursorX = nullptr;    // mouse position in backbuffer pixels
    float* cursorY = nullptr;
    float* cameraAspect = nullptr;   // 16/9 constant read by the 3d projection
    float* resolutionW = nullptr;    // first entry of the resolution table (1920.0)
    float* resolutionH = nullptr;
};
const Globals& Vars();

} // namespace game
