#include "mouselook.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

#include "framerate.h"
#include "game.h"
#include "log.h"
#include "patch.h"

namespace mouselook {
namespace {

constexpr float kRadiansPerCount = 0.0008f; // at sensitivity 1 and the default speed setting
constexpr ULONGLONG kStaleMs = 100;          // motion older than this (menus, pauses) is dropped

float g_sensitivity = 1.0f;
int32_t* g_mouseState = nullptr; // DIMOUSESTATE2: lX, lY, ...
uintptr_t g_pollOrig = 0;
const float* g_cursor = nullptr; // emulation input: cursor x, y and last frame's x, y (+0x10)

std::atomic<long> g_dx{0}, g_dy{0};
std::atomic<ULONGLONG> g_lastTake{0};
std::atomic<bool> g_mouseYaw{false}, g_mousePitch{false}; // this frame's turn came from the mouse

// the game's mouse poll; the counts it reads are summed until the camera takes them
int __cdecl HookedPoll()
{
    const int r = reinterpret_cast<int(__cdecl*)()>(g_pollOrig)();
    const long x = g_mouseState[0], y = g_mouseState[1];
    g_mouseState[0] = g_mouseState[1] = 0; // a failed poll leaves the buffer; never count it twice
    if (GetTickCount64() - g_lastTake.load() > kStaleMs) {
        g_dx = 0;
        g_dy = 0;
    }
    g_dx += x;
    g_dy += y;
    return r;
}

// camera turn from the right stick (pad copy at +0x720, x at +0x18, y at +0x1C):
// yaw speed +0x784 = -0.4 x|x| * speed y setting, pitch +0x780 = 0.4 y|y| * speed x setting,
// with a deadzone and a cap. while the mouse is moving, the stick is replaced by a probe that clears
// the deadzone in the mouse's direction, so the turn's side effects (no auto-centring) run as for a
// stick, then the speeds are set from the counts
using CameraFn = void(__fastcall*)(uint8_t* self, void* edx, float a2);
CameraFn g_cameraOrig;

void __fastcall HookedCamera(uint8_t* self, void* edx, float a2)
{
    g_lastTake = GetTickCount64();
    g_mouseYaw = g_mousePitch = false;
    const long dx = g_dx.exchange(0), dy = g_dy.exchange(0);
    const bool emulating = g_cursor && (g_cursor[0] != g_cursor[4] || g_cursor[1] != g_cursor[5]);
    if (!dx && !dy && !emulating)
        return g_cameraOrig(self, edx, a2);

    float* stick = reinterpret_cast<float*>(self + 0x720 + 0x18);
    float& pitch = *reinterpret_cast<float*>(self + 0x780);
    float& yaw = *reinterpret_cast<float*>(self + 0x784);
    float& centring = *reinterpret_cast<float*>(self + 0x778); // written first once the turn runs
    const float saved[2] = {stick[0], stick[1]};
    constexpr float kProbe = 5100.0f; // 2.0 after the game's scaling
    stick[0] = dx > 0 ? kProbe : dx < 0 ? -kProbe : 0.0f;
    stick[1] = dy > 0 ? kProbe : dy < 0 ? -kProbe : 0.0f;
    const float before = centring;
    centring = -12345.0f;
    g_cameraOrig(self, edx, a2);
    stick[0] = saved[0];
    stick[1] = saved[1];
    if (centring == -12345.0f) { // returned before turning (no camera control now)
        centring = before;
        return;
    }
    const float k = kRadiansPerCount * g_sensitivity;
    if (dx && yaw != 0.0f) { // zero when the camera may not turn
        yaw = -dx * k * static_cast<float>(framerate::CameraSpeed(false));
        g_mouseYaw = true;
    }
    if (dy && pitch != 0.0f) {
        pitch = dy * k * static_cast<float>(framerate::CameraSpeed(true));
        g_mousePitch = true;
    }
}

float Wrap(float a)
{
    constexpr float kPi = 3.14159265f;
    a = std::fmod(a + kPi, 2.0f * kPi);
    return (a < 0.0f ? a + 2.0f * kPi : a) - kPi;
}

// the turn speeds are then applied through an eased angular speed (an acceleration limit, which
// lags and coasts), a pitch cap and a factor of the camera distance. a mouse turn goes straight
// into the angles, keeping the pitch limits, and leaves the eased speed at rest
using ApplyFn = void(__fastcall*)(uint8_t* self, void* edx, float turn);
ApplyFn g_pitchOrig, g_yawOrig;

void __fastcall HookedPitch(uint8_t* self, void* edx, float turn)
{
    if (!g_mousePitch.exchange(false))
        return g_pitchOrig(self, edx, turn);
    float& angle = *reinterpret_cast<float*>(self + 0x360);
    const float lo = *reinterpret_cast<float*>(self + 0x7B0), hi = *reinterpret_cast<float*>(self + 0x7A0);
    *reinterpret_cast<float*>(self + 0x790) = 0.0f;
    angle = Wrap(angle + turn);
    if (angle < lo)
        angle = lo;
    if (hi < angle)
        angle = hi;
}

void __fastcall HookedYaw(uint8_t* self, void* edx, float turn)
{
    if (!g_mouseYaw.exchange(false))
        return g_yawOrig(self, edx, turn);
    float& angle = *reinterpret_cast<float*>(self + 0x364);
    *reinterpret_cast<float*>(self + 0x794) = 0.0f;
    angle = Wrap(angle + turn);
}

} // namespace

void Init(float sensitivity)
{
    using namespace game;
    g_sensitivity = sensitivity;
    g_mouseState = reinterpret_cast<int32_t*>(Operand(MouseState, 1));
    if (At(MouseDelta))
        g_cursor = reinterpret_cast<const float*>(Operand(MouseDelta, 2));
    if (!g_mouseState || !At(MousePollCall) || !At(CameraStick)) {
        LOGF("[mouse] sites missing, mouse look stays stock");
        return;
    }
    // the poll first: without its counts the camera hook would only cancel the stick emulation
    g_pollOrig = patch::RedirectCall(At(MousePollCall), &HookedPoll);
    const bool ok =
        g_pollOrig && patch::Hook(At(CameraStick), &HookedCamera, reinterpret_cast<void**>(&g_cameraOrig));
    if (ok && At(CameraPitchApply) && At(CameraYawApply) &&
        patch::Hook(At(CameraPitchApply), &HookedPitch, reinterpret_cast<void**>(&g_pitchOrig)) &&
        patch::Hook(At(CameraYawApply), &HookedYaw, reinterpret_cast<void**>(&g_yawOrig)))
        LOGF("[mouse] camera turns without easing");
    LOGF("[mouse] camera %s", ok ? "follows mouse counts" : "hook FAILED, mouse look stays stock");
}

} // namespace mouselook
