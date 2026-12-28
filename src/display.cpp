// Borderless and ultrawide.
//
// The game renders the scene and the hud into an internal target sized from its resolution
// list, then copies that into a desktop-sized backbuffer pillarboxed to 16:9. Its 3d camera uses
// a fixed 16:9 aspect and its hud is laid out per axis (width/1280, height/720), so on any other
// screen everything is stretched unless it is boxed. Here the copy fills the backbuffer, the camera
// takes the screen's aspect, and the hud's 2d projection squeezes it back to a centred 16:9 area,
// from which hud elements move out to the screen edges and full-screen overlays stretch across it.

#include "display.h"
#include "game.h"
#include "iat.h"
#include "log.h"
#include "patch.h"

#include <windows.h>
#include <d3d9.h>
#include <libmem/libmem.h>

#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace display {
namespace {

constexpr float kHudAspect = 16.0f / 9.0f;

// ------------------------------------------------------------- borderless

using CreateFn = IDirect3D9*(WINAPI*)(UINT);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                   D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
constexpr size_t kCreateDevice = 16;
constexpr size_t kReset = 16;

iat::Hook g_create;
lm_vmt_t g_d3dVmt{}, g_devVmt{};
bool g_d3dHooked = false, g_devHooked = false;
bool g_borderless = false;
bool g_fakeFullscreen = false; // the game asked for fullscreen and runs in a borderless window
int g_interval = -1; // present interval forced by the frame rate setting, -1 = the game's
HWND g_window = nullptr;

// covers the monitor the game is on with a captionless window
void Restyle(HWND hwnd)
{
    if (!hwnd)
        return;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi))
        return;
    const RECT& r = mi.rcMonitor;
    SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowLongW(hwnd, GWL_EXSTYLE, GetWindowLongW(hwnd, GWL_EXSTYLE) & ~(WS_EX_TOPMOST | WS_EX_WINDOWEDGE));
    SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    LOGF("[borderless] window %ldx%ld at %ld,%ld", r.right - r.left, r.bottom - r.top, r.left, r.top);
}

// the game resizes and restyles its own window too (resolution changes, focus), using its windowed
// style's frame, which leaves the borderless window a frame too large and off the monitor. while
// borderless, its window keeps the monitor rect and the popup style
using SetWindowPosFn = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using SetWindowLongFn = LONG(WINAPI*)(HWND, int, LONG);
iat::Hook g_setWindowPos, g_setWindowLong;

BOOL WINAPI HookedSetWindowPos(HWND hwnd, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    MONITORINFO mi{sizeof(mi)};
    if (g_fakeFullscreen && hwnd && hwnd == g_window &&
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
        x = mi.rcMonitor.left;
        y = mi.rcMonitor.top;
        cx = mi.rcMonitor.right - mi.rcMonitor.left;
        cy = mi.rcMonitor.bottom - mi.rcMonitor.top;
        flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
    }
    return reinterpret_cast<SetWindowPosFn>(g_setWindowPos.original)(hwnd, after, x, y, cx, cy, flags);
}

LONG WINAPI HookedSetWindowLongA(HWND hwnd, int index, LONG value)
{
    if (g_fakeFullscreen && hwnd && hwnd == g_window && index == GWL_STYLE)
        value = WS_POPUP | WS_VISIBLE;
    return reinterpret_cast<SetWindowLongFn>(g_setWindowLong.original)(hwnd, index, value);
}

// returns true when the game asked for exclusive fullscreen and got a window instead
bool Adjust(D3DPRESENT_PARAMETERS* pp)
{
    if (!pp)
        return false;
    const bool toWindow = g_borderless && !pp->Windowed;
    g_fakeFullscreen = toWindow;
    if (toWindow) {
        pp->Windowed = TRUE;
        pp->FullScreen_RefreshRateInHz = 0;
    }
    if (g_interval >= 0)
        pp->PresentationInterval = static_cast<UINT>(g_interval);
    LOGF("[d3d] %ux%u %s, interval 0x%X", pp->BackBufferWidth, pp->BackBufferHeight,
         toWindow ? "fullscreen -> borderless" : pp->Windowed ? "windowed" : "fullscreen", pp->PresentationInterval);
    return toWindow;
}

HRESULT STDMETHODCALLTYPE HookedReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp)
{
    const bool fullscreen = Adjust(pp);
    const HRESULT hr = reinterpret_cast<ResetFn>(LM_VmtGetOriginal(&g_devVmt, kReset))(dev, pp);
    if (SUCCEEDED(hr) && fullscreen)
        Restyle(pp->hDeviceWindow ? pp->hDeviceWindow : g_window);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookedCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus,
                                             DWORD flags, D3DPRESENT_PARAMETERS* pp,
                                             IDirect3DDevice9** out)
{
    const bool fullscreen = Adjust(pp);
    const HRESULT hr = reinterpret_cast<CreateDeviceFn>(LM_VmtGetOriginal(&g_d3dVmt, kCreateDevice))(
        d3d, adapter, type, focus, flags, pp, out);
    if (FAILED(hr) || !out || !*out) {
        LOGF("[d3d] CreateDevice failed 0x%08lX", hr);
        return hr;
    }
    g_window = pp && pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    if (fullscreen)
        Restyle(g_window);
    if (!g_devHooked) {
        g_devHooked = LM_VmtNew(*reinterpret_cast<lm_address_t**>(*out), &g_devVmt) &&
                      LM_VmtHook(&g_devVmt, kReset, reinterpret_cast<lm_address_t>(&HookedReset));
        LOGF("[d3d] device Reset %s", g_devHooked ? "hooked" : "NOT hooked");
    }
    return hr;
}

IDirect3D9* WINAPI HookedCreate(UINT sdk)
{
    IDirect3D9* d3d = reinterpret_cast<CreateFn>(g_create.original)(sdk);
    if (d3d && !g_d3dHooked) {
        g_d3dHooked = LM_VmtNew(*reinterpret_cast<lm_address_t**>(d3d), &g_d3dVmt) &&
                      LM_VmtHook(&g_d3dVmt, kCreateDevice, reinterpret_cast<lm_address_t>(&HookedCreateDevice));
        LOGF("[d3d] CreateDevice %s", g_d3dHooked ? "hooked" : "NOT hooked");
    }
    return d3d;
}

// -------------------------------------------------------------- ultrawide

using MtxOrthoFn = int(__cdecl*)(float* out, float l, float r, float b, float t, float n, float f);
using VoidFn = int(__cdecl*)();
using ClearFn = int(__cdecl*)(unsigned color, float z, int stencil, int flags);
using DrawQuadFn = int(__cdecl*)(void* target, float* color, float x, float y, float w, float h, int, int, int,
                                 int, int);
using FrameEndFn = int(__cdecl*)(float);
using FinalBlitFn = int(__cdecl*)(unsigned char*);

MtxOrthoFn g_mtxOrtho;
VoidFn g_setBackbuffer;
ClearFn g_clear;
DrawQuadFn g_drawQuad;
FrameEndFn g_frameEnd;
FinalBlitFn g_finalBlitOrig;

constexpr uint32_t kScaledCopy = 0x100; // render flag: frame is copied into a larger backbuffer

int BackbufferWidth() { return *reinterpret_cast<int*>(game::Vars().displayInfo + 0x48); }
int BackbufferHeight() { return *reinterpret_cast<int*>(game::Vars().displayInfo + 0x4c); }

// aspect of what the player sees: the backbuffer when the frame is copied into it, the
// render target itself otherwise (windowed)
float ScreenAspect()
{
    const auto& v = game::Vars();
    int w, h;
    if (*v.windowed) {
        w = *v.renderWidth;
        h = *v.renderHeight;
    } else {
        w = BackbufferWidth();
        h = BackbufferHeight();
    }
    return w > 0 && h > 0 ? static_cast<float>(w) / h : kHudAspect;
}

bool Wide(float aspect) { return aspect > kHudAspect + 0.01f; }
bool Narrow(float aspect) { return aspect < kHudAspect - 0.01f; }
// any screen that is not 16:9: the 3d fills it and the hud keeps a centred 16:9 area
bool Reshaped(float aspect) { return Wide(aspect) || Narrow(aspect); }

// the centred 16:9 hud area as the hud projection spans it: x from left over w * kx, y from top over
// h * ky (kx > 1 on a wide screen, ky > 1 on a narrower one, both 1 at 16:9)
struct HudSpan {
    float w = 0.0f, h = 0.0f, kx = 1.0f, ky = 1.0f, left = 0.0f, top = 0.0f;
};

HudSpan CurrentSpan(float aspect)
{
    HudSpan s;
    s.w = static_cast<float>(*game::Vars().renderWidth);
    s.h = static_cast<float>(*game::Vars().renderHeight);
    if (Wide(aspect))
        s.kx = aspect / kHudAspect;
    else if (Narrow(aspect))
        s.ky = kHudAspect / aspect;
    s.left = s.w * (1.0f - s.kx) * 0.5f;
    s.top = s.h * (1.0f - s.ky) * 0.5f;
    return s;
}

// stage 107: copy of the internal target into the backbuffer. stock boxes it to 16:9; any other
// screen gets the whole backbuffer, since the 3d was rendered at the screen's aspect
int __cdecl HookedFinalBlit(unsigned char* stage)
{
    const auto& v = game::Vars();
    const float aspect = ScreenAspect();
    *v.cameraAspect = Reshaped(aspect) ? aspect : kHudAspect;
    if (!Reshaped(aspect) || *v.windowed)
        return g_finalBlitOrig(stage);

    if (*v.renderFlags & kScaledCopy) {
        *v.renderFlags &= ~kScaledCopy;
        g_setBackbuffer();
        g_clear(0xFF000000, 1.0f, 0, 1);
        float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        g_drawQuad(v.internalTarget, white, 0.0f, 0.0f, static_cast<float>(BackbufferWidth()),
                   static_cast<float>(BackbufferHeight()), 0, 1, 1, 0, 0);
        *v.renderFlags |= kScaledCopy;
    }
    return g_frameEnd(0.0f);
}

// the hud's 2d projection, ortho(0, w, h, 0) at stock. the hud is laid out stretched to the whole
// screen; widening the projection's range (x on a wide screen, y on a narrower one) puts it back
// into a centred 16:9 area
int __fastcall HookedUiOrtho(float* ui, void*)
{
    const HudSpan s = CurrentSpan(ScreenAspect());
    return g_mtxOrtho(ui + 796, s.left, s.left + s.w * s.kx, s.top + s.h * s.ky, s.top, 0.0f, 65535.0f);
}

// a vertical field of view widened so the view keeps the 16:9 horizontal one on a narrower screen
float TallerFov(float fovY, float ky) { return 2.0f * std::atan(std::tan(fovY * 0.5f) * ky); }

// the 3d menu panels use two perspective cameras with aspect w/h, and are laid out stretched to
// the whole screen like the 2d hud: their aspect (wide) or field of view (narrower) is widened the
// same way so they keep 16:9. the game cameras build their projection with the screen aspect, so on
// a narrower screen their field of view is widened to keep the 16:9 width (wide is hor+ by itself)
using PerspectiveFn = int(__cdecl*)(float* out, float fovY, float aspect, float zn, float zf, float, float);
PerspectiveFn g_perspectiveOrig;
uint8_t* g_ui = nullptr;        // ui system; its 3d cameras' projections are at +2864 and +3056
uintptr_t g_cameraProjCall = 0; // return address of the game cameras' projection call

int __cdecl HookedPerspective(float* out, float fovY, float aspect, float zn, float zf, float a, float b)
{
    const float screen = ScreenAspect();
    const bool menu =
        g_ui && (out == reinterpret_cast<float*>(g_ui + 2864) || out == reinterpret_cast<float*>(g_ui + 3056));
    if (menu && Wide(screen))
        aspect *= screen / kHudAspect;
    else if ((menu || reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_cameraProjCall) && Narrow(screen))
        fovY = TallerFov(fovY, kHudAspect / screen);
    return g_perspectiveOrig(out, fovY, aspect, zn, zf, a, b);
}

// the part of the window the internal target covers: the client area when windowed, else the
// backbuffer (screen-sized) fitted to the boxed 16:9 area stock used, or all of it when wide
void Viewport(float& x, float& y, float& w, float& h)
{
    const auto& v = game::Vars();
    if (*v.windowed) {
        x = y = 0.0f;
        w = static_cast<float>(*v.renderWidth);
        h = static_cast<float>(*v.renderHeight);
        return;
    }
    const float bw = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
    const float bh = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));
    const float target = Reshaped(bw / bh) ? bw / bh : kHudAspect;
    if (bw / bh > target) {
        h = bh;
        w = std::floor(bh * target);
    } else {
        w = bw;
        h = std::floor(bw / target);
    }
    x = std::floor((bw - w) * 0.5f);
    y = std::floor((bh - h) * 0.5f);
}

// mouse position in hud units (0..1280 x 0..720), following the centred hud
double __cdecl HookedCursorX()
{
    float x, y, w, h;
    Viewport(x, y, w, h);
    const float aspect = w / h;
    if (Wide(aspect)) {
        const float hud = h * kHudAspect;
        x += (w - hud) * 0.5f;
        w = hud;
    }
    return (*game::Vars().cursorX - x) / (w / 1280.0f);
}

double __cdecl HookedCursorY()
{
    float x, y, w, h;
    Viewport(x, y, w, h);
    const float aspect = w / h;
    if (Narrow(aspect)) {
        const float hud = w / kHudAspect;
        y += (h - hud) * 0.5f;
        h = hud;
    }
    return (*game::Vars().cursorY - y) / (h / 720.0f);
}

// ----------------------------------------------------------- hud anchoring
//
// the hud is built from layouts: trees of image and text entries in 1280x720 units, squeezed into
// the centred 16:9 area by the projection above. on a wide screen each layout moves to the side
// it sits on (left/right by the width of a side bar, centred ones stay), full-width images such as
// screen overlays and menu backgrounds are stretched across the screen, and markers placed over
// world positions are re-projected so they land on what they mark.

enum class Kind : uint8_t { Hud, Menu, World, Overlay };
enum class Anchor : uint8_t { Pending, Left, Centre, Right };

struct LayoutInfo {
    const void* data = nullptr;
    Kind kind = Kind::Hud;
    Anchor anchor = Anchor::Pending;
    int frames = 0;      // frames sampled while pending
    const char* owner = "?";
    bool shapeChecked = false; // a layout with no known owner was checked for screen overlay shape
    float minX = 0.0f, maxX = 0.0f; // this frame's extent, ui units
};

// layouts are created and drawn from more than one thread
std::unordered_map<const uint8_t*, LayoutInfo> g_layouts;
CRITICAL_SECTION g_layoutLock;

struct LayoutLock {
    LayoutLock() { EnterCriticalSection(&g_layoutLock); }
    ~LayoutLock() { LeaveCriticalSection(&g_layoutLock); }
};

uintptr_t g_base = 0;

// how the squeezed hud space maps onto the screen: stretched x = left + screen x * k, y = top +
// screen y * ky. on: the screen is not 16:9
struct Squeeze {
    bool on = false;
    float w = 0.0f, h = 0.0f, k = 1.0f, ky = 1.0f, left = 0.0f, top = 0.0f;
};

Squeeze CurrentSqueeze()
{
    Squeeze s;
    const float aspect = ScreenAspect();
    const HudSpan span = CurrentSpan(aspect);
    s.w = span.w;
    s.h = span.h;
    s.on = Reshaped(aspect) && s.w > 0.0f && s.h > 0.0f;
    if (s.on) {
        s.k = span.kx;
        s.ky = span.ky;
        s.left = span.left;
        s.top = span.top;
    }
    return s;
}

// stretches a row-vector matrix (rows 0..3 at m[0], m[4], m[8], m[12]) from the 16:9 area to the screen
void Stretch(float* m, const Squeeze& sq)
{
    m[0] *= sq.k;
    m[4] *= sq.k;
    m[8] *= sq.k;
    m[12] = sq.left + m[12] * sq.k;
    m[1] *= sq.ky;
    m[5] *= sq.ky;
    m[9] *= sq.ky;
    m[13] = sq.top + m[13] * sq.ky;
}

float AnchorOffset(Anchor a, const Squeeze& s)
{
    if (!s.on)
        return 0.0f;
    return a == Anchor::Left ? s.left : a == Anchor::Right ? -s.left : 0.0f;
}

bool InRange(uintptr_t rva, uintptr_t lo, uintptr_t hi) { return rva >= lo && rva < hi; }
bool MenuCode(uintptr_t rva) { return InRange(rva, 0x580000, 0x5D0000); }
bool UiCode(uintptr_t rva) { return MenuCode(rva) || InRange(rva, 0x8A0000, 0x950000); }

// rtti class name of a game object, or ""
const char* ClassName(const void* obj)
{
    const uintptr_t lo = g_base, hi = g_base + 0x2000000;
    auto inImage = [&](uintptr_t p) { return p >= lo && p < hi; };
    const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
    if (!inImage(vt))
        return "";
    const uintptr_t col = *reinterpret_cast<const uintptr_t*>(vt - 4);
    if (!inImage(col))
        return "";
    const uintptr_t td = *reinterpret_cast<const uintptr_t*>(col + 12);
    return inImage(td) ? reinterpret_cast<const char*>(td + 8) : "";
}

// hud parts that follow something in the world
bool FollowsWorld(const char* name)
{
    static const char* const kTags[] = {"LockOn",      "HeadMark",   "TargetCursor", "PointGet",  "Attention",
                                        "StealthKill", "WeakPoint",  "EnemyItem",    "LeftHand",  "EnemyName",
                                        "EnemyTarget", "NpcInfo",    "Grenade",      "Destination", "FreeMission",
                                        "GoalPoint",   "SlashPoint", "CutPoint",     "Site",      "EnemyLog",
                                        "QTE"};
    for (const char* t : kTags)
        if (strstr(name, t))
            return true;
    return false;
}

// screen overlays (visor and ripper tint, damage screen, jamming noise): the whole layout is
// stretched across the screen, frame pieces included
bool ScreenOverlay(const char* name)
{
    static const char* const kTags[] = {"VisorMode", "DepressionScreen", "JammingDie", "JammingWall"};
    for (const char* t : kTags)
        if (strstr(name, t))
            return true;
    return false;
}

using LayoutCreateFn = int(__fastcall*)(uint8_t* owner, void*, int id);
LayoutCreateFn g_layoutCreateOrig;

// a parts object creates its layout: remember what kind of layout it is
int __fastcall HookedLayoutCreate(uint8_t* owner, void* edx, int id)
{
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - g_base;
    const int ok = g_layoutCreateOrig(owner, edx, id);
    const uint8_t* layout = *reinterpret_cast<uint8_t**>(owner + 0x18);
    if (ok && layout) {
        LayoutLock lock;
        LayoutInfo& info = g_layouts[layout];
        info = LayoutInfo{};
        info.data = *reinterpret_cast<const uint8_t* const*>(layout + 0x78);
        info.owner = ClassName(owner);
        info.kind = MenuCode(caller) || strstr(info.owner, "Menu") ? Kind::Menu
                    : FollowsWorld(info.owner)                       ? Kind::World
                    : ScreenOverlay(info.owner)                      ? Kind::Overlay
                                                                     : Kind::Hud;
        LOGF("[hud] layout %p created for %s, kind %d", layout, info.owner, static_cast<int>(info.kind));
    }
    return ok;
}

// side a hud layout sits on, from where its entries are
Anchor Classify(const LayoutInfo& info)
{
    // the minimap and its icon layers (whose entries sit at the origin until placed) are top right
    if (strncmp(info.owner, ".?AVcRadarMap", 13) == 0)
        return Anchor::Right;
    const float centre = (info.minX + info.maxX) * 0.5f;
    if (info.maxX <= 760.0f && centre < 400.0f)
        return Anchor::Left;
    if (info.minX >= 520.0f && centre > 880.0f)
        return Anchor::Right;
    return Anchor::Centre;
}

// draw node type (1 image, 3/4 text, 9 hit area, 0 locator ...), -1 for objects that are not
// draw nodes (the gauges' extension objects), whose same vtable slot does something else
int NodeType(void* node)
{
    static std::unordered_map<uintptr_t, bool> isDrawNode;
    const uintptr_t vt = *reinterpret_cast<uintptr_t*>(node);
    auto it = isDrawNode.find(vt);
    if (it == isDrawNode.end())
        it = isDrawNode.emplace(vt, strncmp(ClassName(node), ".?AVcUIDraw", 11) == 0).first;
    if (!it->second)
        return -1;
    using TypeFn = int(__fastcall*)(void*, void*);
    return (*reinterpret_cast<TypeFn**>(node))[2](node, nullptr);
}

// an entry's horizontal extent in render pixels: images and 9-grid panels by their size, anything
// else by its point
bool EntryExtent(uint8_t* entry, void* node, int type, float& x0, float& x1)
{
    const float* m = reinterpret_cast<const float*>(entry + 0x300);
    const auto* n = reinterpret_cast<const uint8_t*>(node);
    x0 = x1 = m[12];
    float width = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) * *reinterpret_cast<const float*>(n + 4);
    int align;
    if (type == 1) {
        width *= *reinterpret_cast<const float*>(entry + 0x60);
        align = *reinterpret_cast<const int*>(n + 12);
    } else if (type == 2 && n[72] == 0) { // else sized by its texture
        align = *reinterpret_cast<const int*>(n + 28);
    } else {
        return false;
    }
    if (align == 1)
        x0 -= width * 0.5f;
    else if (align == 2)
        x0 -= width;
    x1 = x0 + width;
    return true;
}

// the same vertically
bool EntryExtentY(uint8_t* entry, void* node, int type, float& y0, float& y1)
{
    const float* m = reinterpret_cast<const float*>(entry + 0x300);
    const auto* n = reinterpret_cast<const uint8_t*>(node);
    y0 = y1 = m[13];
    float height = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]) * *reinterpret_cast<const float*>(n + 8);
    int align;
    if (type == 1) {
        height *= *reinterpret_cast<const float*>(entry + 0x64);
        align = *reinterpret_cast<const int*>(n + 16);
    } else if (type == 2 && n[72] == 0) {
        align = *reinterpret_cast<const int*>(n + 32);
    } else {
        return false;
    }
    if (align == 1)
        y0 -= height * 0.5f;
    else if (align == 2)
        y0 -= height;
    y1 = y0 + height;
    return true;
}

// hud placement and full-width stretch, applied to a layout's entry matrices around its draw
thread_local int g_overlayDepth = 0; // overlay layouts being drawn on this thread

class Placement {
public:
    // moveEntries: shift the entries themselves; otherwise only stretch them and leave the shift to
    // the caller (offset())
    // nested: a layout drawn inside another one's node, which only gets the stretch
    Placement(uint8_t* layout, bool moveEntries, bool nested = false);
    ~Placement();
    float offset() const { return offset_; }

private:
    void Setup(uint8_t* layout, bool moveEntries, bool nested);

    bool countsOverlay_ = false;

    float offset_ = 0.0f;
    uint8_t* entries_ = nullptr;
    std::vector<uint8_t> touched_;
    std::vector<float> saved_;
};

Placement::Placement(uint8_t* layout, bool moveEntries, bool nested)
{
    // held until the entries are restored when any are changed, so a draw of the same layout on
    // another thread never sees (and saves) them changed
    EnterCriticalSection(&g_layoutLock);
    Setup(layout, moveEntries, nested);
    if (!entries_)
        LeaveCriticalSection(&g_layoutLock);
}

void Placement::Setup(uint8_t* layout, bool moveEntries, bool nested)
{
    const Squeeze sq = CurrentSqueeze();
    uint8_t* entries = *reinterpret_cast<uint8_t**>(layout + 0x7C);
    const int count = *reinterpret_cast<int*>(layout + 0x80);
    const auto* data = *reinterpret_cast<const uint8_t**>(layout + 0x78);
    if (!entries || count <= 0)
        return;
    LayoutInfo& info = g_layouts[layout];
    if (info.data != data) {
        // the address was another layout's, freed since: its owner and kind no longer apply
        if (info.data && strcmp(info.owner, "?") != 0) {
            LOGF("[hud] layout %p reused by a layout with no owner (was %s)", layout, info.owner);
            info.owner = "?";
            info.kind = Kind::Hud;
        }
        info.data = data;
        info.anchor = Anchor::Pending;
        info.frames = 0;
        info.shapeChecked = false;
    }
    // layouts made outside the parts path have no owner; one with a full-height image at least half
    // the screen wide (the death screen's red edges) is a screen overlay
    if (!nested && info.kind == Kind::Hud && info.owner[0] == '?' && !info.shapeChecked) {
        info.shapeChecked = true;
        for (int i = 0; i < count; ++i) {
            void* node = *reinterpret_cast<void**>(entries + (static_cast<size_t>(i) << 10) + 0x3F0);
            if (!node || NodeType(node) != 1)
                continue;
            const float* n = reinterpret_cast<const float*>(node);
            if (n[1] >= 600.0f && n[2] >= 700.0f) {
                info.kind = Kind::Overlay;
                LOGF("[hud] layout %p (no owner): entry %d is a %.0fx%.0f image, stretched as a screen overlay",
                     layout, i, n[1], n[2]);
                break;
            }
        }
    }

    // an overlay layout and the layouts drawn nested in it are stretched as a whole
    const bool overlay = nested ? g_overlayDepth > 0 : info.kind == Kind::Overlay;
    if (overlay && !nested) {
        ++g_overlayDepth;
        countsOverlay_ = true;
    }

    // per entry: 0 untouched, 1 moved, 2 stretched
    std::vector<uint8_t> what(count, 0);
    const bool classify = !nested && info.kind == Kind::Hud && info.anchor == Anchor::Pending;
    const float unit = sq.w / 1280.0f;
    float minX = 1e9f, maxX = -1e9f;
    bool sampled = false;
    for (int i = 0; i < count; ++i) {
        uint8_t* entry = entries + (static_cast<size_t>(i) << 10);
        void* node = *reinterpret_cast<void**>(entry + 0x3F0);
        if (sq.on && overlay) {
            what[i] = 2;
            continue;
        }
        if (!node)
            continue;
        const int type = NodeType(node);
        if (type < 0)
            continue;
        float x0, x1;
        const bool sized = EntryExtent(entry, node, type, x0, x1);
        // a full-screen image covers the whole screen instead of the 16:9 area (a narrower screen also
        // asks for the full height, so a full-width banner keeps its shape)
        float y0, y1;
        const bool fullHeight = sq.ky == 1.0f || (EntryExtentY(entry, node, type, y0, y1) &&
                                                  y0 <= sq.h * 0.02f && y1 >= sq.h * 0.98f);
        if (sq.on && sized && x0 <= sq.w * 0.02f && x1 >= sq.w * 0.98f && fullHeight) {
            what[i] = 2;
            continue;
        }
        // entries far off screen (hidden ones park at huge coordinates) say nothing about the anchor
        const bool onScreen = sized ? x0 > -sq.w && x1 < sq.w * 2.0f
                                    : std::isfinite(x0) && x0 > -sq.w && x0 < sq.w * 2.0f;
        if (classify && type > 0 && type != 9 && unit > 0.0f && onScreen) {
            sampled = true;
            minX = std::min(minX, x0 / unit);
            maxX = std::max(maxX, x1 / unit);
        }
    }
    if (classify && sampled) {
        info.minX = minX;
        info.maxX = maxX;
        if (++info.frames >= 3) {
            info.anchor = Classify(info);
            static const char* const kNames[] = {"pending", "left", "centre", "right"};
            LOGF("[hud] layout %p (%s) %d entries, x %.0f..%.0f -> %s", layout, info.owner, count, minX, maxX,
                 kNames[static_cast<int>(info.anchor)]);
        }
    }
    if (!sq.on)
        return;

    offset_ = nested ? 0.0f : AnchorOffset(info.anchor, sq);
    const float offset = moveEntries ? offset_ : 0.0f;
    saved_.resize(static_cast<size_t>(count) * 8);
    for (int i = 0; i < count; ++i) {
        if (what[i] == 0 && offset == 0.0f)
            continue;
        float* m = reinterpret_cast<float*>(entries + (static_cast<size_t>(i) << 10) + 0x300);
        float* s = &saved_[static_cast<size_t>(i) * 8];
        s[0] = m[0], s[1] = m[4], s[2] = m[8], s[3] = m[12];
        s[4] = m[1], s[5] = m[5], s[6] = m[9], s[7] = m[13];
        if (what[i] == 2) {
            Stretch(m, sq);
        } else {
            m[12] += offset;
            what[i] = 1;
        }
        entries_ = entries;
    }
    if (entries_)
        touched_ = std::move(what);
}

Placement::~Placement()
{
    if (countsOverlay_)
        --g_overlayDepth;
    if (!entries_)
        return;
    for (size_t i = 0; i < touched_.size(); ++i) {
        if (!touched_[i])
            continue;
        float* m = reinterpret_cast<float*>(entries_ + (i << 10) + 0x300);
        const float* s = &saved_[i * 8];
        m[0] = s[0], m[4] = s[1], m[8] = s[2], m[12] = s[3];
        m[1] = s[4], m[5] = s[5], m[9] = s[6], m[13] = s[7];
    }
    LeaveCriticalSection(&g_layoutLock);
}

// the two layout draws copy each entry's world matrix (render target pixels, row vectors) as they
// draw it. placement is applied around the draw only, so the game's own logic (layouts placed next
// to other layouts, hit tests) keeps the stock positions
using LayoutDrawFn = void*(__fastcall*)(uint8_t* layout, void*, void* ctx, int a3, int a4, float a5, float* a6,
                                        float* a7, float a8);
LayoutDrawFn g_layoutDrawOrig;

void* __fastcall HookedLayoutDraw(uint8_t* layout, void* edx, void* ctx, int a3, int a4, float a5, float* a6,
                                  float* a7, float a8)
{
    Placement placement(layout, true);
    return g_layoutDrawOrig(layout, edx, ctx, a3, a4, a5, a6, a7, a8);
}

using HudDrawFn = unsigned(__cdecl*)(int, unsigned, int, int, int, float*, float*, int, uint8_t* layout, int pass,
                                     float* translate);
HudDrawFn g_hudDrawOrig;
uintptr_t g_hudDrawStart = 0, g_hudDrawEnd = 0;

unsigned __cdecl HookedHudDraw(int a1, unsigned a2, int a3, int a4, int a5, float* a6, float* a7, int a8,
                               uint8_t* layout, int pass, float* translate)
{
    // it adds `translate` to every entry it draws and hands it down to the layouts nested in its
    // nodes (it calls itself for those), so the shift goes there and nested layouts follow it
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool nested = caller >= g_hudDrawStart && caller < g_hudDrawEnd;
    Placement placement(layout, false, nested);
    if (nested || !translate)
        return g_hudDrawOrig(a1, a2, a3, a4, a5, a6, a7, a8, layout, pass, translate);
    float moved[4] = {translate[0] + placement.offset(), translate[1], translate[2], translate[3]};
    return g_hudDrawOrig(a1, a2, a3, a4, a5, a6, a7, a8, layout, pass, moved);
}

using WorldToScreenFn = int(__fastcall*)(void* camera, void*, float* out, const float* in);
WorldToScreenFn g_worldToScreenOrig;

bool RadarMap(float& scale, float& shift, float& scaleY, float& shiftY);
uintptr_t g_radarUpdate = 0; // its address; it is 0x852 bytes long
constexpr uintptr_t kRadarOriginCall = 0x2E4; // return offset of its map origin projection

// hud markers over world positions: the 3d camera covers the whole screen, the hud space only the
// centred 16:9 area, so the projected x is moved to where that area's projection puts it
int __fastcall HookedWorldToScreen(void* camera, void* edx, float* out, const float* in)
{
    const int r = g_worldToScreenOrig(camera, edx, out, in);
    const uintptr_t at = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const uintptr_t caller = at - g_base;
    // the minimap projects points on its 3d map and uses them as positions in its own layout
    float scale, shift, scaleY, shiftY;
    if (g_radarUpdate && at - g_radarUpdate < 0x852) {
        if (RadarMap(scale, shift, scaleY, shiftY)) {
            if (at - g_radarUpdate == kRadarOriginCall) {
                // the map origin's offset from the minimap centre is rotated with the map to scroll
                // the background grid, so it stays in screen pixels on both axes, as at 16:9
                const float cx = 1094.0f * *game::Vars().renderWidth / 1280.0f;
                const float cy = 144.0f * *game::Vars().renderHeight / 720.0f;
                out[0] = cx + out[0] - (cx * scale + shift);
                out[1] = cy + out[1] - (cy * scaleY + shiftY);
            } else {
                out[0] = (out[0] - shift) / scale;
                out[1] = (out[1] - shiftY) / scaleY;
            }
        }
    } else if (UiCode(caller)) {
        const Squeeze sq = CurrentSqueeze();
        if (sq.on) {
            out[0] = sq.w * 0.5f + (out[0] - sq.w * 0.5f) * sq.k;
            out[1] = sq.h * 0.5f + (out[1] - sq.h * 0.5f) * sq.ky;
        }
    }
    return r;
}

// the cameras build their view frustum (culling, screen-filling effects) for a fixed 16:9;
// on another screen it and the camera's own aspect get the screen's (and on a narrower one the
// widened field of view), so they cover what is shown
using FrustumFn = void*(__fastcall*)(float* f, void*, float fovY, float zn, float zf, int ax, int ay);
FrustumFn g_frustumOrig;

void* __fastcall HookedFrustum(float* f, void* edx, float fovY, float zn, float zf, int ax, int ay)
{
    const float aspect = ScreenAspect();
    if (ax == 16 && ay == 9 && Narrow(aspect))
        fovY = TallerFov(fovY, kHudAspect / aspect);
    void* r = g_frustumOrig(f, edx, fovY, zn, zf, ax, ay);
    if (ax == 16 && ay == 9 && Reshaped(aspect)) {
        const float c = std::cos(fovY * 0.5f), sx = std::sin(fovY * 0.5f) * aspect;
        const float len = std::sqrt(sx * sx + c * c);
        f[24] = aspect;
        f[25] = c / len;
        f[26] = sx / len;
        // the camera owning it (frustum at +0x2D0) keeps a 16:9 aspect of its own at +0x90 that
        // screen-filling effects size themselves from
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(f) - 0x2D0 + 0x90) = aspect;
    }
    return r;
}

// ui primitives on their way to the render list. the screen slide strip spans 0..render width
// with its own matrix (+16), so it is stretched like a full-width image
using PrimSubmitFn = int(__fastcall*)(void* list, void*, void* prim, int priority, int sort);
PrimSubmitFn g_primSubmitOrig;
uintptr_t g_screenSlideVt = 0;

int __fastcall HookedPrimSubmit(void* list, void* edx, void* prim, int priority, int sort)
{
    if (prim && g_screenSlideVt && *reinterpret_cast<uintptr_t*>(prim) == g_screenSlideVt) {
        const Squeeze sq = CurrentSqueeze();
        if (sq.on)
            Stretch(reinterpret_cast<float*>(prim) + 4, sq);
    }
    return g_primSubmitOrig(list, edx, prim, priority, sort);
}

// movies are placed by a rect in 1280x720 units (negative = full size, centred) that fills the
// screen; it is fitted to the centred 16:9 area so they keep their shape between black bars
using MovieDrawFn = void(__cdecl*)(uint8_t* work);
MovieDrawFn g_movieDrawOrig;

void __cdecl HookedMovieDraw(uint8_t* work)
{
    const Squeeze sq = CurrentSqueeze();
    float* rect = reinterpret_cast<float*>(work + 136); // x, y, w, h
    if (!sq.on)
        return g_movieDrawOrig(work);
    const float saved[4] = {rect[0], rect[1], rect[2], rect[3]};
    const float w = rect[2] < 0.0f ? 1280.0f : rect[2];
    const float x = rect[0] < 0.0f ? (1280.0f - w) * 0.5f : rect[0];
    const float h = rect[3] < 0.0f ? 720.0f : rect[3];
    const float y = rect[1] < 0.0f ? (720.0f - h) * 0.5f : rect[1];
    rect[2] = w / sq.k;
    rect[0] = 640.0f + (x - 640.0f) / sq.k;
    rect[3] = h / sq.ky;
    rect[1] = 360.0f + (y - 360.0f) / sq.ky;
    g_movieDrawOrig(work);
    memcpy(rect, saved, sizeof(saved));
}

// a ui mask clips by a rect it computes in layout pixels, which the game then sets as the scissor
// directly; the hud is drawn through the widened projection, so the rect is mapped the same way
using MaskDrawFn = void*(__fastcall*)(void* self, void* edx, float* a2, void* entry);
MaskDrawFn g_maskDrawOrig;
float* g_maskRect = nullptr; // x, y, w, h

void* __fastcall HookedMaskDraw(void* self, void* edx, float* a2, void* entry)
{
    void* r = g_maskDrawOrig(self, edx, a2, entry);
    const float aspect = ScreenAspect();
    if (*reinterpret_cast<int*>(static_cast<uint8_t*>(self) + 4) && Reshaped(aspect)) {
        const HudSpan s = CurrentSpan(aspect);
        g_maskRect[0] = (g_maskRect[0] - s.left) / s.kx;
        g_maskRect[2] /= s.kx;
        g_maskRect[1] = (g_maskRect[1] - s.top) / s.ky;
        g_maskRect[3] /= s.ky;
    }
    return r;
}

// the minimap's 3d map is drawn in the world, placed by unprojecting a fixed screen point and
// clipped by a fixed scissor, both in full-width pixels. they are mapped to where the minimap's
// frame is drawn: through the widened hud projection, after its move to the right edge
bool g_hudEdges = false;
using ScissorFn = int(__cdecl*)(int x, int y, int w, int h);
using UnprojectFn = void(__fastcall*)(void* camera, void* edx, float* out, const float* in);
ScissorFn g_setScissor;
UnprojectFn g_unproject;

// screen = layout * scale + shift for the minimap, per axis; false when the screen is 16:9
bool RadarMap(float& scale, float& shift, float& scaleY, float& shiftY)
{
    const float aspect = ScreenAspect();
    if (!Reshaped(aspect))
        return false;
    const HudSpan s = CurrentSpan(aspect);
    scale = 1.0f / s.kx;
    shift = ((g_hudEdges ? -s.left : 0.0f) - s.left) * scale;
    scaleY = 1.0f / s.ky;
    shiftY = -s.top * scaleY;
    return true;
}

int __cdecl HookedRadarScissor(int x, int y, int w, int h)
{
    float scale, shift, scaleY, shiftY;
    if (RadarMap(scale, shift, scaleY, shiftY)) {
        x = static_cast<int>(x * scale + shift + 0.5f);
        w = static_cast<int>(w * scale + 0.5f);
        y = static_cast<int>(y * scaleY + shiftY + 0.5f);
        h = static_cast<int>(h * scaleY + 0.5f);
    }
    return g_setScissor(x, y, w, h);
}

void __fastcall HookedRadarUnproject(void* camera, void* edx, float* out, const float* in)
{
    float p[4] = {in[0], in[1], in[2], in[3]};
    float scale, shift, scaleY, shiftY;
    if (RadarMap(scale, shift, scaleY, shiftY)) {
        p[0] = p[0] * scale + shift;
        p[1] = p[1] * scaleY + shiftY;
    }
    g_unproject(camera, edx, out, p);
}

// screen-space effect particles (the ripper tint, screen flashes) are sized from the screen height
// for a 16:9 frame; on a wide screen the screen-filling ones are stretched about the screen centre
// so they cover it. others (sparks over the screen) keep their shape
using ParticleMatrixFn = int(__cdecl*)(float* out, float* tmp, const uint8_t* particle);
ParticleMatrixFn g_particleMatrixOrig;

int __cdecl HookedParticleMatrix(float* out, float* tmp, const uint8_t* particle)
{
    const int r = g_particleMatrixOrig(out, tmp, particle);
    if (!(particle[8] & 2))
        return r;
    const float aspect = ScreenAspect();
    if (!Reshaped(aspect))
        return r;
    // screen-filling ones are placed at the screen centre (their local quad is ~12.8 units wide, so
    // the world scale alone does not tell their size); stretch those
    const float* w = reinterpret_cast<const float*>(particle + 64); // world, render target pixels
    const float scale = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    const float rw = static_cast<float>(*game::Vars().renderWidth);
    const float rh = static_cast<float>(*game::Vars().renderHeight);
    const bool centred = std::fabs(w[12] - rw * 0.5f) < rw * 0.1f && std::fabs(w[13] - rh * 0.5f) < rh * 0.15f;
    if (centred && scale >= 100.0f) {
        // clip x (wide) or y (narrower) scaled about 0 = the screen centre
        const int axis = Wide(aspect) ? 0 : 1;
        const float k = Wide(aspect) ? aspect / kHudAspect : kHudAspect / aspect;
        out[axis] *= k;
        out[axis + 4] *= k;
        out[axis + 8] *= k;
        out[axis + 12] *= k;
    }
    return r;
}

template <typename T> T Fn(game::Site s) { return reinterpret_cast<T>(game::At(s)); }

} // namespace

void InitDevice(bool borderless, int presentInterval)
{
    g_borderless = borderless;
    g_interval = presentInterval;
    if (!borderless && presentInterval < 0)
        return;
    // runs before the game creates its device: the asi loader loads us before WinMain
    const bool ok = iat::HookImport("d3d9.dll", "Direct3DCreate9", 0, reinterpret_cast<uintptr_t>(&HookedCreate),
                                    0, g_create);
    LOGF("[d3d] Direct3DCreate9 %s", ok ? "hooked" : "NOT FOUND");
    if (borderless &&
        iat::HookImport("user32.dll", "SetWindowPos", 0, reinterpret_cast<uintptr_t>(&HookedSetWindowPos), 0,
                        g_setWindowPos) &&
        iat::HookImport("user32.dll", "SetWindowLongA", 0, reinterpret_cast<uintptr_t>(&HookedSetWindowLongA), 0,
                        g_setWindowLong))
        LOGF("[borderless] the game's own window moves keep it borderless");
}

bool WideScreen()
{
    return Wide(static_cast<float>(GetSystemMetrics(SM_CXSCREEN)) / GetSystemMetrics(SM_CYSCREEN));
}

void InitUltrawide(bool hudEdges)
{
    using namespace game;
    const Globals& v = Vars();
    const Site need[] = {FinalBlit, UiOrtho, CursorX, CursorY, MtxOrtho, SetBackbuffer, ClearTarget,
                         DrawQuad, FrameEnd, IsWindowed, RenderWidth, RenderHeight};
    for (Site s : need)
        if (!At(s)) {
            LOGF("[ultrawide] disabled: %s not found", Name(s));
            return;
        }
    if (!v.cameraAspect || !v.renderFlags || !v.displayInfo || !v.internalTarget || !v.cursorX ||
        !v.cursorY) {
        LOGF("[ultrawide] disabled: game globals not found");
        return;
    }

    g_mtxOrtho = Fn<MtxOrthoFn>(MtxOrtho);
    g_setBackbuffer = Fn<VoidFn>(SetBackbuffer);
    g_clear = Fn<ClearFn>(ClearTarget);
    g_drawQuad = Fn<DrawQuadFn>(DrawQuad);
    g_frameEnd = Fn<FrameEndFn>(FrameEnd);

    // the camera reads the aspect constant every frame; it is rewritten each frame
    if (!patch::Unprotect(reinterpret_cast<uintptr_t>(v.cameraAspect), sizeof(float))) {
        LOGF("[ultrawide] disabled: aspect constant not writable");
        return;
    }
    const bool ok = patch::Hook(At(FinalBlit), &HookedFinalBlit, reinterpret_cast<void**>(&g_finalBlitOrig)) &&
                    patch::Hook(At(UiOrtho), &HookedUiOrtho) && patch::Hook(At(CursorX), &HookedCursorX) &&
                    patch::Hook(At(CursorY), &HookedCursorY);
    LOGF("[ultrawide] %s", ok ? "on" : "hooks FAILED");
    g_ui = reinterpret_cast<uint8_t*>(Operand(UiManager, 1));
    g_cameraProjCall = At(CameraProjCall) ? At(CameraProjCall) + 5 : 0;
    if (At(Perspective) &&
        patch::Hook(At(Perspective), &HookedPerspective, reinterpret_cast<void**>(&g_perspectiveOrig)))
        LOGF("[ultrawide] 3d menus kept 16:9, cameras keep the 16:9 width on narrower screens");

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    InitializeCriticalSection(&g_layoutLock);
    g_screenSlideVt = At(ScreenSlideVt) ? Operand(ScreenSlideVt, 2) : 0;
    if (At(PrimSubmit) &&
        patch::Hook(At(PrimSubmit), &HookedPrimSubmit, reinterpret_cast<void**>(&g_primSubmitOrig)))
        LOGF("[ultrawide] screen slides stretched");
    if (At(ParticleMatrix) &&
        patch::Hook(At(ParticleMatrix), &HookedParticleMatrix, reinterpret_cast<void**>(&g_particleMatrixOrig)))
        LOGF("[ultrawide] screen effects cover the screen");
    if (At(ViewFrustum) && patch::Hook(At(ViewFrustum), &HookedFrustum, reinterpret_cast<void**>(&g_frustumOrig)))
        LOGF("[ultrawide] view frustum follows the screen");
    if (At(WorldToScreen) &&
        patch::Hook(At(WorldToScreen), &HookedWorldToScreen, reinterpret_cast<void**>(&g_worldToScreenOrig)))
        LOGF("[ultrawide] hud markers follow the wide view");
    g_maskRect = At(MaskRect) ? reinterpret_cast<float*>(Operand(MaskRect, 2)) : nullptr;
    if (g_maskRect && At(MaskDraw) &&
        patch::Hook(At(MaskDraw), &HookedMaskDraw, reinterpret_cast<void**>(&g_maskDrawOrig)))
        LOGF("[ultrawide] ui clip rects follow the hud projection");
    g_hudEdges = hudEdges;
    g_radarUpdate = At(RadarUpdate);
    if (At(RadarScissor) && At(RadarUnproject)) {
        g_setScissor = reinterpret_cast<ScissorFn>(patch::RedirectCall(At(RadarScissor), &HookedRadarScissor));
        g_unproject = reinterpret_cast<UnprojectFn>(patch::RedirectCall(At(RadarUnproject), &HookedRadarUnproject));
        LOGF("[ultrawide] minimap map placed in its frame");
    }
    if (At(MovieDraw) && patch::Hook(At(MovieDraw), &HookedMovieDraw, reinterpret_cast<void**>(&g_movieDrawOrig)))
        LOGF("[ultrawide] movies keep 16:9");
    if (!hudEdges)
        return;
    g_hudDrawStart = At(LayoutDraw2);
    g_hudDrawEnd = g_hudDrawStart + 0x749; // its size; the nested call comes from inside it
    if (At(LayoutDraw) && At(LayoutDraw2) && At(LayoutCreate) &&
        patch::Hook(At(LayoutCreate), &HookedLayoutCreate, reinterpret_cast<void**>(&g_layoutCreateOrig)) &&
        patch::Hook(At(LayoutDraw), &HookedLayoutDraw, reinterpret_cast<void**>(&g_layoutDrawOrig)) &&
        patch::Hook(At(LayoutDraw2), &HookedHudDraw, reinterpret_cast<void**>(&g_hudDrawOrig)))
        LOGF("[ultrawide] hud anchored to the screen edges");
    else
        LOGF("[ultrawide] hud anchoring unavailable");
}

} // namespace display
