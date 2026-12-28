// Resolution list from the monitor's modes.
//
// Stock offers six fixed entries (index 5 = 1920x1080 .. 0 = 800x600), labelled by messages
// OPTION_SEL_35..40 in messoption.mcd. Here row 1 of the graphics menu walks the monitor's mode
// list instead. The chosen mode is written into the first resolution slot (the one labelled
// 1920x1080) and applied through it, so the save keeps a stock index. Labels are new messages
// appended to the menu's message database, built from the glyphs the stock labels already use -
// the same thing the Shield build's cOptionMenuGraphicParts::addVideoModeStrings does.

#include "resmenu.h"
#include "config.h"
#include "game.h"
#include "mcd.h"
#include "log.h"
#include "patch.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace resmenu {
namespace {

struct Mode {
    int w, h;
    std::string label;
};
std::vector<Mode> g_modes;
int g_sel = -1;

// extended copies, each with the original it was made from. kept for the session: a menu that
// is still open may point at any of them.
struct Built {
    std::vector<uint8_t> original, extended;
};
std::vector<Built> g_built;

size_t DbSize(const uint8_t* b)
{
    static const uint32_t stride[5] = {16, 8, 40, 20, 8};
    size_t size = 40;
    for (int i = 0; i < 5; ++i)
        size = std::max<size_t>(size, *reinterpret_cast<const uint32_t*>(b + 8 * i) +
                                          size_t(*reinterpret_cast<const uint32_t*>(b + 8 * i + 4)) * stride[i]);
    return size;
}

// ui string element `elem` of the menu: points its message holder at an extended database
bool Inject(uint8_t* menu, int elem)
{
    auto* layout = *reinterpret_cast<uint8_t**>(menu + 0x18);
    if (!layout || elem < 0 || static_cast<uint32_t>(elem) >= *reinterpret_cast<uint32_t*>(layout + 0x80))
        return false;
    auto* e = *reinterpret_cast<uint8_t**>(*reinterpret_cast<uint8_t**>(layout + 0x7c) + (elem << 10) + 1008);
    if (!e)
        return false;
    using TypeFn = int(__fastcall*)(void*, void*);
    if (reinterpret_cast<TypeFn>((*reinterpret_cast<void***>(e))[2])(e, nullptr) != 3)
        return false;
    auto* holder = *reinterpret_cast<uint8_t**>(e + 20);
    if (!holder)
        return false;
    auto*& data = *reinterpret_cast<const uint8_t**>(holder + 4);
    if (!data)
        return false;
    for (const Built& b : g_built)
        if (b.extended.data() == data)
            return true; // already ours
    std::vector<std::string> labels;
    for (const Mode& m : g_modes)
        labels.push_back(m.label);
    std::vector<uint8_t> nb = mcd::AddLabels(data, labels);
    if (nb.empty())
        return false;
    const size_t size = DbSize(data);
    const Built* use = nullptr;
    for (const Built& b : g_built)
        if (b.original.size() == size && memcmp(b.original.data(), data, size) == 0)
            use = &b;
    if (!use) {
        g_built.push_back({std::vector<uint8_t>(data, data + size), std::move(nb)});
        use = &g_built.back();
        LOGF("[resmenu] %zu labels added to the menu text (%zu bytes)", g_modes.size(), use->extended.size());
    }
    // retail's holder only points into the loaded menu file (the Shield build added an owned flag
    // at +8; here +8 is something else), so swapping the pointer is all it takes
    data = use->extended.data();
    return true;
}

// ------------------------------------------------------------------- menu

using OptionSetFn = char(__fastcall*)(uint8_t*, void*, int, int);
using SetTextFn = void(__fastcall*)(uint8_t*, void*, int, const char*, int, int);
using PlaySoundFn = int(__cdecl*)(const char*, int);
OptionSetFn g_optionSet;
SetTextFn g_setText;
PlaySoundFn g_playSound;
int* g_savedIndex = nullptr;   // the save's resolution index, 5 = first slot
uint32_t* g_requests = nullptr; // render requests: 0x400 switches to slot 0

int ModeOf(int w, int h)
{
    for (size_t i = 0; i < g_modes.size(); ++i)
        if (g_modes[i].w == w && g_modes[i].h == h)
            return static_cast<int>(i);
    return -1;
}

void SetSlot(const Mode& m)
{
    const auto& v = game::Vars();
    *v.resolutionW = static_cast<float>(m.w);
    *v.resolutionH = static_cast<float>(m.h);
}

constexpr int kSlot = 5; // menu index of the first resolution slot

// a pick is applied once stepping stops and no device reset is pending. the game resizes its
// render targets lazily, from "the size before the last change" to "the new size"; two changes
// inside one reset leave targets at a size neither names, and the frame comes out scaled wrong.
bool g_pending = false;
ULONGLONG g_steppedAt = 0;
int* g_resetRequested = nullptr;
int* g_deviceLost = nullptr;

void ApplyWhenSettled()
{
    // the pick lives in the first slot: the saved index stays on it, so neither a save loaded
    // later nor the menu's revert-on-cancel can switch to a stock entry
    if (*g_savedIndex != kSlot)
        *g_savedIndex = kSlot;
    if (!g_pending || GetTickCount64() - g_steppedAt < 400)
        return;
    if ((*g_requests & 0x400) || *g_resetRequested || *g_deviceLost)
        return;
    g_pending = false;
    const Mode& m = g_modes[g_sel];
    const auto& v = game::Vars();
    if (*v.renderWidth == m.w && *v.renderHeight == m.h && *v.resolutionW == m.w && *v.resolutionH == m.h)
        return;
    SetSlot(m);
    *g_requests |= 0x400;
    config::SaveResolution(m.w, m.h);
    LOGF("[resmenu] -> %s", m.label.c_str());
}

// the 3d menus' camera sits at a distance looked up from the saved resolution index (5.82 for
// 600 lines .. 10.5 for 1080), i.e. where 1 unit = 100 render pixels fills the 54.43 degree view.
// any other height needs the distance worked out instead
void __stdcall SetUiCameraEye(float* eye)
{
    const int h = *game::Vars().renderHeight;
    eye[0] = 0.0f;
    eye[1] = 0.0f;
    eye[2] = -(h * 0.005f) / std::tan(0.9499827f * 0.5f);
    eye[3] = 1.0f;
}

// the stock function leaves edx alone and its callers rely on that (whole-program codegen)
__declspec(naked) void HookedUiCameraEye()
{
    __asm {
        push edx
        push ecx
        push dword ptr [esp + 12]
        call SetUiCameraEye
        pop ecx
        pop edx
        mov eax, [esp + 4]
        ret 4
    }
}

// end of frame (two render stages call it; stock returns 1)
int __cdecl HookedFrameEnd(float)
{
    ApplyWhenSettled();
    return 1;
}

// row 1 of the graphics menu. value is the current index +-1 when the player steps, the current
// index itself when the menu just shows it
char __fastcall HookedOptionSet(uint8_t* menu, void* edx, int row, int value)
{
    if (row != 1 || g_modes.empty())
        return g_optionSet(menu, edx, row, value);

    int& shown = *reinterpret_cast<int*>(menu + 0xF4);
    const int elem = *reinterpret_cast<int*>(menu + 0x3C);
    if (g_sel < 0) {
        const auto& v = game::Vars();
        g_sel = ModeOf(*v.renderWidth, *v.renderHeight);
        if (g_sel < 0)
            g_sel = ModeOf(static_cast<int>(*v.resolutionW), static_cast<int>(*v.resolutionH));
        if (g_sel < 0)
            g_sel = static_cast<int>(g_modes.size()) - 1;
    }
    const int step = value > shown ? 1 : value < shown ? -1 : 0;
    const int n = static_cast<int>(g_modes.size());
    if (step) {
        g_sel = (g_sel + step + n) % n;
        *g_savedIndex = kSlot;
        g_pending = true;
        g_steppedAt = GetTickCount64();
        g_playSound("core_se_sys_cursor", 0);
    }
    if (!Inject(menu, elem)) {
        // labels unavailable: behave like stock
        return g_optionSet(menu, edx, row, value);
    }
    g_setText(menu, nullptr, elem, mcd::LabelName(g_sel).c_str(), 0, -1);
    shown = kSlot;
    return 1;
}

std::string AspectName(int w, int h)
{
    const double a = static_cast<double>(w) / h;
    const struct {
        double a;
        const char* name;
    } known[] = {{5.0 / 4, "5:4"},   {4.0 / 3, "4:3"},   {3.0 / 2, "3:2"},     {16.0 / 10, "16:10"},
                 {15.0 / 9, "15:9"}, {16.0 / 9, "16:9"}, {64.0 / 27, "21:9"}, {32.0 / 10, "32:10"},
                 {32.0 / 9, "32:9"}};
    for (const auto& k : known)
        if (a > k.a * 0.985 && a < k.a * 1.015)
            return std::string("(") + k.name + ")";
    int x = w, y = h;
    while (y) {
        const int t = x % y;
        x = y;
        y = t;
    }
    if (w / x <= 64 && h / x <= 64) {
        char b[24];
        snprintf(b, sizeof(b), "(%d:%d)", w / x, h / x);
        return b;
    }
    return {};
}

void ListModes(bool anyAspect)
{
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    std::vector<std::pair<int, int>> list;
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i)
        if (dm.dmBitsPerPel == 32 && dm.dmPelsWidth >= 800 && dm.dmPelsHeight >= 600)
            list.emplace_back(static_cast<int>(dm.dmPelsWidth), static_cast<int>(dm.dmPelsHeight));
    list.emplace_back(GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    std::sort(list.begin(), list.end(), [](auto a, auto b) {
        return a.first * a.second != b.first * b.second ? a.first * a.second < b.first * b.second : a < b;
    });
    list.erase(std::unique(list.begin(), list.end()), list.end());
    // the desktop's own aspect (16:9, or 16:10 on a steam deck): stock fits the frame into 16:9
    // inside it, while a borderless window would stretch any other aspect to the screen
    const double desktop = static_cast<double>(GetSystemMetrics(SM_CXSCREEN)) / GetSystemMetrics(SM_CYSCREEN);
    for (auto [w, h] : list) {
        const double ratio = static_cast<double>(w) / h;
        if (!anyAspect && (ratio > desktop * 1.01 || ratio < desktop * 0.99))
            continue;
        char b[48];
        const std::string aspect = AspectName(w, h);
        snprintf(b, sizeof(b), aspect.empty() ? "%dx%d" : "%dx%d %s", w, h, aspect.c_str());
        g_modes.push_back({w, h, b});
    }
}

} // namespace

void Init(int startW, int startH, bool menu, bool anyAspect)
{
    using namespace game;
    const auto& v = Vars();
    if (!v.resolutionW || !v.resolutionH || !v.renderWidth) {
        LOGF("[resmenu] disabled: resolution table not found");
        return;
    }
    // the table is read-only data; the menu rewrites the slot whenever the pick changes
    if (!patch::Unprotect(reinterpret_cast<uintptr_t>(v.resolutionW), sizeof(float)) ||
        !patch::Unprotect(reinterpret_cast<uintptr_t>(v.resolutionH), sizeof(float))) {
        LOGF("[resmenu] disabled: resolution table not writable");
        return;
    }
    ListModes(anyAspect);
    if (g_modes.empty())
        return;

    // the first slot starts at the remembered mode, else the desktop's
    int w = startW > 0 ? startW : GetSystemMetrics(SM_CXSCREEN);
    int h = startH > 0 ? startH : GetSystemMetrics(SM_CYSCREEN);
    if (ModeOf(w, h) < 0) {
        // the slot must be a display mode or the game disables it; fall back to the largest listed
        LOGF("[resmenu] %dx%d is not a listed mode - using %dx%d", w, h, g_modes.back().w, g_modes.back().h);
        w = g_modes.back().w;
        h = g_modes.back().h;
    }
    SetSlot({w, h, {}});
    if (At(UiCameraEye) && patch::Hook(At(UiCameraEye), &HookedUiCameraEye))
        LOGF("[resmenu] 3d menu camera follows the render height");
    // the boot render size is looked up per saved index too (5 = 1920x1080), and the largest stock
    // entry no wider than it wins: every index takes case 5, which boots the pick
    if (const uintptr_t at = At(BootRenderSize); at && At(BootRenderCases)) {
        patch::Write(reinterpret_cast<int*>(at + 0x01), w);
        patch::Write(reinterpret_cast<int*>(at + 0x10), h);
        for (int i = 0; i < 6; ++i)
            patch::Write(reinterpret_cast<uintptr_t*>(At(BootRenderCases)) + i, at);
    }
    // the boot size comes from the saved index's hardcoded resolution; every index boots the pick
    if (const uintptr_t at = At(BootWindowSizes)) {
        // (width imm, height imm) offsets of the six cases, the last is the default case
        static const int kImm[6][2] = {{0x01, 0x06}, {0x0D, 0x12}, {0x19, 0x1E},
                                       {0x25, 0x2A}, {0x31, 0x36}, {0x42, 0x3D}};
        for (const auto& c : kImm) {
            patch::Write(reinterpret_cast<int*>(at + c[0]), w);
            patch::Write(reinterpret_cast<int*>(at + c[1]), h);
        }
    }
    if (!menu) {
        LOGF("[resmenu] first slot %dx%d", w, h);
        return;
    }
    const Site need[] = {OptionSet, ResIndexStore, ResApply, SetText, PlaySound, FrameEnd, ResetRequest,
                         DeviceLost};
    for (Site s : need)
        if (!At(s)) {
            LOGF("[resmenu] menu disabled: %s not found", Name(s));
            return;
        }

    g_savedIndex = reinterpret_cast<int*>(Operand(ResIndexStore, 2));
    g_requests = reinterpret_cast<uint32_t*>(Operand(ResApply, 2));
    g_setText = reinterpret_cast<SetTextFn>(At(SetText));
    g_playSound = reinterpret_cast<PlaySoundFn>(At(PlaySound));
    g_resetRequested = reinterpret_cast<int*>(Operand(ResetRequest, 2));
    g_deviceLost = reinterpret_cast<int*>(Operand(DeviceLost, 1));
    const bool ok = patch::Hook(At(OptionSet), &HookedOptionSet, reinterpret_cast<void**>(&g_optionSet)) &&
                    patch::Hook(At(FrameEnd), &HookedFrameEnd);
    LOGF("[resmenu] %zu modes, first slot %dx%d, menu %s", g_modes.size(), w, h, ok ? "hooked" : "NOT hooked");
}

} // namespace resmenu
