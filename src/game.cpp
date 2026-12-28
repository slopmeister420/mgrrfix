#include "game.h"
#include "log.h"

#include <windows.h>
#include <cstring>

namespace game {
namespace {

struct Expected {
    const char* name;
    uint32_t rva;
    uint32_t len;
    const uint8_t* bytes;
    const uint8_t* mask;
};

#define SITE(name, rva, len, bytes, mask)                                                     \
    static const uint8_t name##_b[] = {_UNPACK bytes};                                        \
    static const uint8_t name##_m[] = {_UNPACK mask};
#define _UNPACK(...) __VA_ARGS__
#include "addresses.inc"
#undef SITE

const Expected kSites[] = {
#define SITE(name, rva, len, bytes, mask) {#name, rva, len, name##_b, name##_m},
#include "addresses.inc"
#undef SITE
};

uintptr_t g_at[SiteCount];
Globals g_vars;

bool Matches(uintptr_t at, const Expected& e)
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(at), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT ||
        at + e.len > reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize)
        return false;
    const auto* p = reinterpret_cast<const uint8_t*>(at);
    for (uint32_t i = 0; i < e.len; ++i)
        if ((p[i] & e.mask[i]) != (e.bytes[i] & e.mask[i]))
            return false;
    return true;
}

template <typename T> T* Ptr(Site s, uint32_t offset)
{
    return reinterpret_cast<T*>(Operand(s, offset));
}

} // namespace

int Resolve(uintptr_t base)
{
    int ok = 0;
    for (int i = 0; i < SiteCount; ++i) {
        const uintptr_t at = base + kSites[i].rva;
        g_at[i] = Matches(at, kSites[i]) ? at : 0;
        if (g_at[i])
            ++ok;
        else
            LOGF("[game] %s does not match at +0x%X - unknown build?", kSites[i].name, kSites[i].rva);
    }

    // mov eax, [abs32]
    g_vars.renderWidth = Ptr<int>(RenderWidth, 1);
    g_vars.renderHeight = Ptr<int>(RenderHeight, 1);
    g_vars.limiterMode = Ptr<int>(LimiterMode, 1);
    g_vars.windowed = Ptr<int>(IsWindowed, 1);
    // FadeStepA: test [flags], 4000h
    g_vars.uiFlags = Ptr<uint32_t>(FadeStepA, 2);
    // FinalBlit: mov eax,[flags] / mov esi,offset info / push offset target
    g_vars.renderFlags = Ptr<uint32_t>(FinalBlit, 0x07);
    g_vars.displayInfo = Ptr<uint8_t>(FinalBlit, 0x24);
    g_vars.internalTarget = Ptr<void>(FinalBlit, 0x4f);
    // CursorX: fsubr [cursor] / CursorY likewise
    g_vars.cursorX = Ptr<float>(CursorX, 0x44);
    g_vars.cursorY = Ptr<float>(CursorY, 0x45);
    // fld [abs32]
    g_vars.cameraAspect = Ptr<float>(CameraAspect, 2);
    g_vars.resolutionW = Ptr<float>(ResTableW, 2);
    g_vars.resolutionH = Ptr<float>(ResTableH, 2);
    // the two copies of each must agree, or this is not the code we think it is
    if (Ptr<float>(CameraAspect2, 2) != g_vars.cameraAspect)
        g_vars.cameraAspect = nullptr;
    if (Ptr<float>(ResTableW2, 2) != g_vars.resolutionW || Ptr<float>(ResTableH2, 2) != g_vars.resolutionH)
        g_vars.resolutionW = g_vars.resolutionH = nullptr;
    return ok;
}

uintptr_t At(Site s)
{
    return s < SiteCount ? g_at[s] : 0;
}

const char* Name(Site s)
{
    return s < SiteCount ? kSites[s].name : "?";
}

uintptr_t Operand(Site s, uint32_t offset)
{
    const uintptr_t at = At(s);
    if (!at || offset + 4 > kSites[s].len)
        return 0;
    uint32_t v;
    memcpy(&v, reinterpret_cast<const void*>(at + offset), 4);
    return v;
}

const Globals& Vars()
{
    return g_vars;
}

} // namespace game
