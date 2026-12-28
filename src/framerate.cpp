// Frame rate unlock that keeps game speed.
//
// Game logic advances in 60 Hz frames. Each frame the slow-rate manager measures the frame time
// and turns it into a step (1.0 at 60 fps) that it multiplies into every slow-rate category, the
// rate objects scale their movement, animation and timers by. Stock clamps that step to 1..2, so
// it only ever covered drops to 30 fps. Here the floor is lifted and the frame limiter paces the
// target rate instead of 60. What does not go through the step - integer frame counters in the
// hud timers, typing text, subtitle timers, the player's input buffers, button-mash qtes and the
// slow-rate units' durations - advances on whole 60 Hz ticks. In-game cutscenes, 30 fps at stock,
// run on the step too, their frame counters at their own 30 Hz.

#include "framerate.h"
#include "game.h"
#include "log.h"
#include "patch.h"

#include <windows.h>
#include <intrin.h>
#include <d3d9.h>
#include <timeapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace framerate {
namespace {

constexpr double kMinStep = 60.0 / 1000.0; // up to 1000 fps
constexpr double kMaxStep = 2.0;           // stock: below 30 fps the game slows down

double g_freq = 0.0;
double g_period = 0.0; // seconds per frame, 0 = no limiter (vsync paces)
HANDLE g_timer = nullptr;

// 60 Hz ticks elapsed this frame, for counters that step by whole frames
int g_ticks = 1;
double g_tickAcc = 0.0;

double Now()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart / g_freq;
}

// ------------------------------------------------------------------ limiter

double g_next = 0.0;

void WaitUntil(double t)
{
    for (;;) {
        const double left = t - Now();
        if (left <= 0.0)
            return;
        // sleep most of it, spin the last bit
        if (left > 0.0015) {
            if (g_timer) {
                LARGE_INTEGER due;
                due.QuadPart = -static_cast<LONGLONG>((left - 0.001) * 1e7);
                if (SetWaitableTimer(g_timer, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(g_timer, INFINITE);
            } else {
                Sleep(static_cast<DWORD>((left - 0.001) * 1000.0));
            }
        } else {
            YieldProcessor();
        }
    }
}

using PresentFn = int(__cdecl*)();
PresentFn g_present; // the game's present, which the stock limiter calls before it waits

// end of frame: present, then pace. stock waits for 1/60 s (1/30 s in 30 fps scenes) since the
// last frame; the target rate takes its place
bool g_variable = true; // the current scene scales by the measured step (else: fixed 30 fps)
bool g_unlockCutscenes = false; // 30 fps scenes (in-game cutscenes) take the measured step too
float g_native = 1.0f;          // 60 Hz frames per frame of the scene's own rate: 2 in those scenes

int __cdecl HookedLimiter()
{
    g_present();
    const int* mode = game::Vars().limiterMode;
    // scenes with a fixed step need exactly 30; 30 fps scenes with a variable step (the front-end
    // menus) scale like everything else and take the target rate
    const double period = mode && *mode == 1 && !g_variable ? 1.0 / 30.0 : g_period;
    const double now = Now();
    if (period <= 0.0) {
        g_next = now;
        return 0;
    }
    // after a hitch, start counting again instead of racing to catch up
    if (g_next <= 0.0 || now - g_next > period * 4.0 || g_next - now > period)
        g_next = now;
    else
        WaitUntil(g_next);
    g_next += period;
    return 0;
}

// --------------------------------------------------------------- frame step

double g_last = 0.0;

// menu key repeat (pad and keyboard each have a delay and an interval in frames) and the ui
// animations' time step are tuned for 60 fps; rescaled every frame so they keep that speed
struct Repeat {
    int* delay = nullptr;
    int* interval = nullptr;
    int baseDelay = 0, baseInterval = 0, setDelay = -1, setInterval = -1;

    void Scale(double scale)
    {
        if (!delay)
            return;
        // the game set new values itself: those are the base from now on
        if (*delay != setDelay || *interval != setInterval) {
            baseDelay = *delay;
            baseInterval = *interval;
        }
        setDelay = std::max(1, static_cast<int>(std::lround(baseDelay * scale)));
        setInterval = std::max(1, static_cast<int>(std::lround(baseInterval * scale)));
        *delay = setDelay;
        *interval = setInterval;
    }
};
Repeat g_padRepeat, g_keyRepeat;
double g_smoothStep = 1.0;

// menu fades step by a fixed amount per frame (0.066, 0.2; doubled in the fixed 30 fps mode). the
// ui's own animations already scale by the step, these do not: they get the step multiplied in
float g_fade066 = 0.066f, g_fade2 = 0.2f;
float g_fade132 = 0.132f, g_fade4 = 0.4f; // the 30 fps scene amounts
float g_stepScale = 1.0f; // step in variable scenes, 1 in fixed ones

// inline per-frame steps in menu/ui code (tools/fadescan.py): each instruction's constant is
// repointed to its own copy, scaled by the step every frame
struct FadeSite {
    game::Site site;
    int operand;
    float value;
};
const FadeSite kFades[] = {
#define FADE(name, operand, value) {game::name, operand, value},
#include "fades.inc"
#undef FADE
};
constexpr size_t kFadeCount = sizeof(kFades) / sizeof(kFades[0]);
float g_fadeScaled[kFadeCount];

// 30 fps scenes double these per-frame amounts; unlocked, they are per 30 Hz frame of the scene
bool Fixed30() { return (*game::Vars().uiFlags & 0x4000) != 0; }
float __cdecl FadeStepValue() { return Fixed30() ? g_fade132 : g_fade066; }
float __cdecl FadeStepCValue() { return Fixed30() ? g_fade4 : g_fade2; }

// the stock getters keep ecx and edx, and their callers rely on that (whole-program codegen)
__declspec(naked) void HookedFadeStep()
{
    __asm { push ecx
            push edx
            call FadeStepValue
            pop edx
            pop ecx
            ret }
}
__declspec(naked) void HookedFadeStepC()
{
    __asm { push ecx
            push edx
            call FadeStepCValue
            pop edx
            pop ecx
            ret }
}

void ScaleUi(double step)
{
    g_smoothStep += (step - g_smoothStep) * 0.1;
    const double scale = g_variable ? 1.0 / g_smoothStep : 1.0;
    g_padRepeat.Scale(scale);
    g_keyRepeat.Scale(scale);
    g_stepScale = g_variable ? static_cast<float>(step) : 1.0f;
    g_fade066 = 0.066f * g_stepScale;
    g_fade2 = 0.2f * g_stepScale;
    const float fixed = g_native > 1.0f ? g_stepScale : 1.0f;
    g_fade132 = 0.132f * fixed;
    g_fade4 = 0.4f * fixed;
    for (size_t i = 0; i < kFadeCount; ++i)
        g_fadeScaled[i] = kFades[i].value * g_stepScale;
}

// faster menus: while a menu screen is up, the step - which drives the menus' animations, fades
// and frame counters - is g_menuSpeed times the frame time. the world is stopped behind them
float g_menuSpeed = 1.0f;
volatile bool g_menuShown = false; // set by a shown menu screen's update, used by the next frame

using MenuUpdateFn = int(__fastcall*)(void* self, void*);
MenuUpdateFn g_menuUpdateOrig;

// menu screens among the ui parts sharing this update. not the weapon wheel, codec or battle
// result, which run with the world
bool MenuClass(const char* name)
{
    static const char* const kTags[] = {"PauseMenu",   "TitleMenu",      "TitleDisp",     "TitleStart",
                                        "OptionMenu",  "ConfigMenu",     "SaveDataLoad",  "ChapterSelect",
                                        "ChapterBg",   "ChapterResult",  "Collection",    "Customize",
                                        "VRMission",   "GameResult",     "GameAllResult", "ResultBg",
                                        "GameOver",    "HelpMenu",       "ComboListMenu", "MenuKeyInfo"};
    for (const char* t : kTags)
        if (strstr(name, t))
            return true;
    return false;
}

bool IsMenuScreen(const void* self)
{
    static uintptr_t vts[256];
    static bool menu[256];
    static int count = 0;
    const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(self);
    for (int i = 0; i < count; ++i)
        if (vts[i] == vt)
            return menu[i];
    const uintptr_t col = *reinterpret_cast<const uintptr_t*>(vt - 4);
    const uintptr_t td = col ? *reinterpret_cast<const uintptr_t*>(col + 12) : 0;
    const bool m = td && MenuClass(reinterpret_cast<const char*>(td + 8));
    if (count < 256) {
        vts[count] = vt;
        menu[count++] = m;
    }
    return m;
}

int __fastcall HookedMenuUpdate(void* self, void* edx)
{
    const int r = g_menuUpdateOrig(self, edx);
    if (*reinterpret_cast<const int*>(static_cast<uint8_t*>(self) + 4) == 2 && IsMenuScreen(self))
        g_menuShown = true;
    return r;
}

// slow-rate manager, once per frame. variable = 0 asks for a fixed step (30 fps scenes)
void __fastcall HookedUpdateDelta(char* self, void*, int variable, float fixed)
{
    // an unlocked 30 fps scene runs on the measured step; what counts its frames keeps counting
    // them at its own 30 Hz
    const bool unlocked = !variable && g_unlockCutscenes && fixed > 1.0f;
    g_native = unlocked ? fixed : 1.0f;
    if (unlocked)
        variable = 1;
    g_variable = variable != 0;
    float& step = *reinterpret_cast<float*>(self + 124);
    float& frameMs = *reinterpret_cast<float*>(self + 140);
    const double now = Now();
    const double dt = g_last > 0.0 ? now - g_last : 1.0 / 60.0;
    g_last = now;
    frameMs = static_cast<float>(dt * 1000.0);
    if (!variable) {
        step = fixed;
    } else {
        double s = dt * 60.0;
        if (s < kMinStep)
            s = kMinStep;
        if (s > kMaxStep)
            s = kMaxStep;
        step = static_cast<float>(s);
    }
    if (g_menuShown) {
        g_menuShown = false;
        step *= g_menuSpeed;
    }
    ScaleUi(step / g_native);
    g_tickAcc += step / g_native;
    g_ticks = static_cast<int>(g_tickAcc);
    g_tickAcc -= g_ticks;
    if (g_ticks > 3) {
        g_ticks = 3;
        g_tickAcc = 0.0;
    }
}

// realtime cutscenes follow their movie/audio stream, whose frame number is a whole 30 Hz frame,
// so they posed only on those. the event clock gets the frame plus how far the stream is into it
// (time since the frame changed over the measured frame interval), in 1/64 frames: frame and frame
// count are scaled alike so the clock's ratio is unchanged, and the stored values are restored after
constexpr int kSub = 64;
using MovieFrameFn = int(__cdecl*)(int id);
using MovieInfoFn = uint8_t*(__cdecl*)(int id);
using EventClockFn = int(__fastcall*)(uint8_t* self, void* edx, int out);
MovieFrameFn g_movieFrame;
MovieInfoFn g_movieInfo;
EventClockFn g_eventClockOrig;
int g_trueFrame = 0, g_trueCount = 0;
bool g_clockScaled = false;
uint8_t g_fakeInfo[32];

int __cdecl SmoothMovieFrame(int id)
{
    static int lastId = -1, lastFrame = -1;
    static double changed = 0.0, interval = 1.0 / 30.0;
    const int frame = g_movieFrame(id);
    g_trueFrame = frame;
    g_clockScaled = false;
    if (frame < 0)
        return frame;
    const double now = Now();
    if (id != lastId || frame != lastFrame) {
        if (id == lastId && frame == lastFrame + 1)
            interval += (std::clamp(now - changed, 1.0 / 120.0, 0.1) - interval) * 0.2;
        lastId = id;
        lastFrame = frame;
        changed = now;
    }
    double into = std::min((now - changed) / interval, 0.98);
    if (const uint8_t* info = g_movieInfo(id)) // never past the last frame
        into = std::min(into, std::max(0.0, *reinterpret_cast<const int*>(info + 8) - 1.0 - frame));
    g_clockScaled = true;
    return static_cast<int>((frame + into) * kSub);
}

uint8_t* __cdecl ScaledMovieInfo(int id)
{
    uint8_t* info = g_movieInfo(id);
    if (!info || !g_clockScaled)
        return info;
    memcpy(g_fakeInfo, info, sizeof(g_fakeInfo));
    g_trueCount = *reinterpret_cast<int*>(info + 8);
    *reinterpret_cast<int*>(g_fakeInfo + 8) = (g_trueCount - 1) * kSub + 1;
    return g_fakeInfo;
}

int __fastcall HookedEventClock(uint8_t* self, void* edx, int out)
{
    g_clockScaled = false;
    const int r = g_eventClockOrig(self, edx, out);
    if (g_clockScaled) { // it stores the stream's frame and frame count
        *reinterpret_cast<int*>(self + 0x50) = g_trueFrame;
        *reinterpret_cast<int*>(self + 0x54) = g_trueCount;
        g_clockScaled = false;
    }
    return r;
}

// ++counter > limit -> reset, true. the counters belong to hud timers that count 60 Hz frames
int __cdecl CountFrames(int* counter, int limit)
{
    *counter += g_ticks;
    if (*counter <= limit)
        return 0;
    *counter = 0;
    return 1;
}

// the stock counter keeps edx, and its callers rely on that
__declspec(naked) void HookedFrameCounter()
{
    __asm { push edx
            push dword ptr [esp + 12]
            push dword ptr [esp + 12]
            call CountFrames
            add esp, 8
            pop edx
            ret }
}

// slow-rate units (slow motion, hit stop) run for a number of frames. the stock update takes one
// off per call; this adds back what does not belong to this frame's ticks before it runs
using MoveFn = void(__fastcall*)(char*, void*);
MoveFn g_moveOrig;

void __fastcall HookedSlowRateMove(char* self, void* edx)
{
    if (g_ticks != 1) {
        const int adjust = 1 - g_ticks;
        for (char* u = *reinterpret_cast<char**>(self + 56); u; u = *reinterpret_cast<char**>(u + 44)) {
            if (*reinterpret_cast<int*>(u + 8) <= 0 || !*reinterpret_cast<int*>(u + 28))
                continue;
            int& delay = *reinterpret_cast<int*>(u + 36);
            int& length = *reinterpret_cast<int*>(u + 32);
            if (delay > 0)
                delay = delay + adjust > 1 ? delay + adjust : 1;
            else
                length = length + adjust > 1 ? length + adjust : 1;
        }
    }
    g_moveOrig(self, edx);
}

// text that types itself out shows one more character every n frames of a per-node counter
using MsgTickFn = int(__fastcall*)(char*, void*, int, int, float, int);
MsgTickFn g_msgTickOrig;

int __fastcall HookedMsgTick(char* node, void* edx, int a, int b, float dt, int c)
{
    int& count = *reinterpret_cast<int*>(node + 0xB0);
    const int every = *reinterpret_cast<int*>(node + 0xB4);
    int& shown = *reinterpret_cast<int*>(node + 0xB8);
    const int ticks = g_variable ? g_ticks : 1;
    // no tick this frame: cancel the original's increment
    if (ticks == 0 && every > 0)
        --count;
    const int r = g_msgTickOrig(node, edx, a, b, dt, c);
    for (int i = 1; i < ticks; ++i)
        if (every > 0 && every <= ++count) {
            ++shown;
            count = 0;
        }
    return r;
}

// menu text scrambles in letter by letter: each character's animation counts one frame per call.
// from the per-frame node update it runs once per 60 Hz tick (zero or more times a frame)
using MsgAnimFn = int*(__fastcall*)(void*, void*, int*);
MsgAnimFn g_msgAnimOrig;
uintptr_t g_msgAnimFrameCall = 0; // return address of the per-frame call

int* __fastcall HookedMsgAnim(void* font, void* edx, int* state)
{
    if (!g_variable || g_ticks == 1 || reinterpret_cast<uintptr_t>(_ReturnAddress()) != g_msgAnimFrameCall)
        return g_msgAnimOrig(font, edx, state);
    if (g_ticks == 0) {
        if (state[45] > 0)
            state[46] = 1; // what a call that advances nothing leaves set
        return state;
    }
    int* r = nullptr;
    for (int i = 0; i < g_ticks; ++i)
        r = g_msgAnimOrig(font, edx, state);
    return r;
}

// screen fades (scripted fade in/out, the ui fade) and the battle result popup count whole frames per
// update (fade length, count-up, how long the result stays up); their per-frame updates run once per
// 60 Hz tick
using TickedUpdateFn = void(__fastcall*)(void*, void*);
TickedUpdateFn g_uiFadeOrig, g_resultOrig, g_fadeCountdownOrig;

void RunTicked(TickedUpdateFn update, void* self, void* edx)
{
    const int ticks = g_variable ? g_ticks : 1;
    for (int i = 0; i < ticks; ++i)
        update(self, edx);
}

void __fastcall HookedUiFade(void* self, void* edx) { RunTicked(g_uiFadeOrig, self, edx); }
void __fastcall HookedFadeCountdown(void* self, void* edx) { RunTicked(g_fadeCountdownOrig, self, edx); }
void __fastcall HookedResult(void* self, void* edx) { RunTicked(g_resultOrig, self, edx); }

// the battle result stays up for a number of frames (360) the display manager takes one off per
// update; shifted so it takes off this frame's 60 Hz ticks
using ResultManagerFn = void(__fastcall*)(void*, void*);
ResultManagerFn g_resultManagerOrig;
int* g_resultHold = nullptr;
bool g_skipResultOnLeave = false;
const uintptr_t* g_resultPlayer = nullptr; // the player object; its position is at +0x50

// the battle barriers are stage collision bodies named _BA../_ba.. (havok rigid bodies in each stage
// chunk's collision sets; one body can hold every wall of an area). moving through one (a ray along
// the player's movement hits its shape) skips the result, as a button press does: the count-up jumps
// to its end, then the result closes
const uintptr_t* g_scrManager = nullptr; // stage manager: 8 chunks at +8, 2184 bytes each

struct Barrier {
    void* shape;
    const float* transform; // rotation columns, then translation (4 x float4)
};
Barrier g_barriers[64];
int g_barrierCount = 0;

// havok rigid body: shape +16, motion state (world transform) +24, name +120 (low bit is a flag)
bool BarrierBody(uintptr_t body, Barrier& out)
{
    const char* name = reinterpret_cast<const char*>(*reinterpret_cast<const uintptr_t*>(body + 120) & ~1u);
    if (!name || (!strstr(name, "_BA") && !strstr(name, "_ba")))
        return false;
    out.shape = *reinterpret_cast<void**>(body + 16);
    out.transform = *reinterpret_cast<const float**>(body + 24);
    return out.shape && out.transform;
}

void FindBarriers()
{
    g_barrierCount = 0;
    const uintptr_t scr = g_scrManager ? *g_scrManager : 0;
    if (!scr)
        return;
    using IntFn = int(__fastcall*)(void*, void*);
    using BodyFn = void(__fastcall*)(void*, void*, uintptr_t* out, int index);
    __try {
        for (int u = 0; u < 8; ++u) {
            const auto* unit = reinterpret_cast<const uint32_t*>(scr + 8 + u * 2184);
            if (!unit[531])
                continue;
            for (int c = 0; c < static_cast<int>(unit[530]) && c < 16; ++c) {
                void* set = reinterpret_cast<void*>(unit[512 + c]);
                if (!set)
                    continue;
                void** vt = *reinterpret_cast<void***>(set);
                if (!reinterpret_cast<IntFn>(vt[2])(set, nullptr))
                    continue;
                const int bodies = reinterpret_cast<IntFn>(vt[3])(set, nullptr);
                for (int b = 0; b < bodies && g_barrierCount < 64; ++b) {
                    uintptr_t body = 0;
                    reinterpret_cast<BodyFn>(vt[5])(set, nullptr, &body, b);
                    if (body && BarrierBody(body, g_barriers[g_barrierCount]))
                        ++g_barrierCount;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOGF("[result] barrier lookup faulted after %d", g_barrierCount);
    }
}

// world point into the body's space: R^T (p - t)
void ToLocal(const float* m, const float* p, float* out)
{
    const float d[3] = {p[0] - m[12], p[1] - m[13], p[2] - m[14]};
    for (int c = 0; c < 3; ++c)
        out[c] = m[c * 4] * d[0] + m[c * 4 + 1] * d[1] + m[c * 4 + 2] * d[2];
    out[3] = 0.0f;
}

// does the segment from -> to pass through a barrier wall (havok shape castRayImpl, vtable slot 5)
bool CrossesBarrier(const float* from, const float* to)
{
    using CastRayFn = bool*(__fastcall*)(void* shape, void*, bool* hit, const float* input, float* output);
    __try {
        for (int i = 0; i < g_barrierCount; ++i) {
            const Barrier& b = g_barriers[i];
            alignas(16) float input[12] = {};
            ToLocal(b.transform, from, input);
            ToLocal(b.transform, to, input + 4);
            alignas(16) float output[24] = {};
            output[4] = 1.0f;                             // hit fraction
            reinterpret_cast<int*>(output)[5] = -1;       // extra info
            for (int k = 8; k < 16; ++k)
                reinterpret_cast<int*>(output)[k] = -1;   // shape keys
            bool hit = false;
            (*reinterpret_cast<CastRayFn**>(b.shape))[5](b.shape, nullptr, &hit, input, output);
            if (hit && output[4] < 1.0f)
                return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOGF("[result] barrier ray faulted");
        g_barrierCount = 0;
    }
    return false;
}

void SkipResultOnLeave(void* manager, int& hold)
{
    static const void* tracked = nullptr;
    static bool crossed = false;
    static float last[3] = {};
    auto* result = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(manager) + 16);
    const uintptr_t player = g_resultPlayer ? *g_resultPlayer : 0;
    if (!result || !player || hold <= 0) {
        tracked = nullptr;
        return;
    }
    constexpr float kWaist = 1.0f; // above the floor, so the ray meets walls rather than the ground
    const float* pos = reinterpret_cast<const float*>(player + 0x50);
    const float now[3] = {pos[0], pos[1] + kWaist, pos[2]};
    if (tracked != result) {
        tracked = result;
        crossed = false;
        FindBarriers();
    } else if (!crossed) {
        const float dx = now[0] - last[0], dy = now[1] - last[1], dz = now[2] - last[2];
        if (dx * dx + dy * dy + dz * dz > 1e-6f && CrossesBarrier(last, now))
            crossed = true;
    }
    last[0] = now[0], last[1] = now[1], last[2] = now[2];
    if (!crossed)
        return;
    *reinterpret_cast<int*>(result + 960) = 1; // count-up skipped
    if (*reinterpret_cast<int*>(result + 964))  // count-up done: close
        hold = 1;
}

void __fastcall HookedResultManager(void* self, void* edx)
{
    int& hold = *g_resultHold;
    if (g_skipResultOnLeave)
        SkipResultOnLeave(self, hold);
    if (g_variable && hold > 0)
        hold = std::max(1, hold + 1 - g_ticks);
    g_resultManagerOrig(self, edx);
}


// subtitles and codec text stay up for a number of frames, counted down once per update
using SubtitleFn = void(__fastcall*)(char*, void*);
SubtitleFn g_subtitleOrig;

void __fastcall HookedSubtitleUpdate(char* window, void* edx)
{
    const int state = *reinterpret_cast<int*>(window + 0x1E8);
    int& left = *reinterpret_cast<int*>(window + 0x1F4);
    if (state != 2 || left == -1 || !g_variable || g_ticks == 1) {
        g_subtitleOrig(window, edx);
        return;
    }
    // shift the count so the stock decrement takes off this frame's ticks; undone when the stock
    // update does not count this frame (paused, waiting on voice)
    const int before = left;
    left = g_ticks == 0 ? left + 1 : std::max(1, left - (g_ticks - 1));
    const int set = left;
    g_subtitleOrig(window, edx);
    if (*reinterpret_cast<int*>(window + 0x1E8) == 2 && left == set)
        left = before;
}

// the player's input routine keeps buffered presses (dodge, attack, the parry press: 8-15 frame
// windows) as counters it takes one off per call, and counts how many frames the stick has been
// tilted (a parry needs the tilt under 15). per call the count moves by this frame's 60 Hz ticks
constexpr int kInputCountdowns[] = {924,  925,  926,  927,  2394, 2395, 2396, 2397, 2398, 2400, 2401, 2402,
                                    2404, 2405, 2406, 2409, 2410, 2411, 2412, 2413, 2414, 2415, 2418, 2419,
                                    2420, 2421, 2422, 2423, 2424, 2425, 3578};
constexpr int kTiltFrames = 2399;
constexpr int kHoldTimer = 3578; // counts down to -1 rather than 0

using PlayerInputFn = void(__fastcall*)(int*, void*);
PlayerInputFn g_playerInputOrig, g_playerInput2Orig;

// trace hook: sees every call before the routine runs
using InputObserver = void (*)(int*);
InputObserver g_inputObserver = nullptr;
// the frame-rate hooks are live (otherwise the input hooks only serve the observer)
bool g_paceActive = false;

void PaceInput(PlayerInputFn orig, int* pl, void* edx)
{
    if (g_inputObserver)
        g_inputObserver(pl);
    if (!g_paceActive || !g_variable || g_ticks == 1) {
        orig(pl, edx);
        return;
    }
    constexpr size_t n = sizeof(kInputCountdowns) / sizeof(kInputCountdowns[0]);
    int before[n];
    for (size_t i = 0; i < n; ++i)
        before[i] = pl[kInputCountdowns[i]];
    const int tilt = pl[kTiltFrames];
    orig(pl, edx);
    for (size_t i = 0; i < n; ++i) {
        int& v = pl[kInputCountdowns[i]];
        if (v != before[i] - 1)
            continue; // not counted this call, or set afresh
        const int floor = kInputCountdowns[i] == kHoldTimer ? -1 : 0;
        v = std::max(floor, before[i] - g_ticks);
    }
    if (pl[kTiltFrames] == tilt + 1)
        pl[kTiltFrames] = tilt + g_ticks;
}

void __fastcall HookedPlayerInput(int* pl, void* edx) { PaceInput(g_playerInputOrig, pl, edx); }
void __fastcall HookedPlayerInput2(int* pl, void* edx) { PaceInput(g_playerInput2Orig, pl, edx); }

// button-mash qte: presses fill a meter (or a press count) that is measured against frames
// elapsed, or drains by one per frame, with a 300 frame limit
constexpr int kMashMeter = 594, kMashFrames = 595;
using MashFn = void(__fastcall*)(int*, void*);
MashFn g_mashOrig;

void __fastcall HookedMash(int* pl, void* edx)
{
    if (!g_variable || g_ticks == 1) {
        g_mashOrig(pl, edx);
        return;
    }
    const int meter = pl[kMashMeter], frames = pl[kMashFrames];
    g_mashOrig(pl, edx);
    if (pl[kMashFrames] == frames + 1)
        pl[kMashFrames] = frames + g_ticks;
    if (pl[kMashMeter] == meter - 1) // drained, no press this frame
        pl[kMashMeter] = std::max(0, meter - g_ticks);
}

// boot logos fade in, hold and fade out by 1/60 per call; they run before the frame step is set
// up, so they get their own clock: one stock update per 1/60 s of real time
uintptr_t g_base = 0; // game module

using LogoFn = void(__fastcall*)(float*, void*);
LogoFn g_logoOrig;
double g_logoNext = 0.0;

bool g_skipIntro = false, g_paceLogos = false;

void __fastcall HookedLogo(float* logo, void* edx)
{
    if (g_skipIntro) {
        // the flag the sequence sets after its last logo
        *reinterpret_cast<int*>(reinterpret_cast<char*>(logo) + 0x1A0) = 1;
        return;
    }
    if (!g_paceLogos) {
        g_logoOrig(logo, edx);
        return;
    }
    const double now = Now();
    if (g_logoNext <= 0.0 || now - g_logoNext > 0.25)
        g_logoNext = now;
    int updates = 0;
    for (; updates < 4 && now >= g_logoNext; ++updates)
        g_logoNext += 1.0 / 60.0;
    // a press skips the logo; it is only seen by an update in the frame it happens
    const uint32_t pressed = *reinterpret_cast<const uint32_t*>(g_base + 0x177B914);
    if (!updates && (pressed & 0x1F0))
        updates = 1;
    while (updates--)
        g_logoOrig(logo, edx);
}

// camera turn speed (the sensitivity setting). every camera (free camera, blade mode, aiming)
// adds stick * speed to its angles once per frame, so the step is multiplied in
using SensFn = double(__cdecl*)();
SensFn g_sensXOrig, g_sensYOrig;

// the mouse feeds the same virtual stick from its per-frame movement, which already follows the
// frame rate, so frames where it moved keep the stock speed
const float* g_cursor = nullptr;     // x, y
const float* g_cursorPrev = nullptr; // x, y last frame

float SensScale()
{
    if (g_cursor && g_cursorPrev && (g_cursor[0] != g_cursorPrev[0] || g_cursor[1] != g_cursorPrev[1]))
        return 1.0f;
    return g_stepScale;
}

double __cdecl HookedSensX() { return g_sensXOrig() * SensScale(); }
double __cdecl HookedSensY() { return g_sensYOrig() * SensScale(); }

int RefreshRate()
{
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        return static_cast<int>(dm.dmDisplayFrequency);
    return 60;
}

} // namespace

double CameraSpeed(bool x)
{
    const SensFn f = x ? g_sensXOrig : g_sensYOrig;
    if (f)
        return f();
    const uintptr_t at = game::At(x ? game::CameraSensX : game::CameraSensY);
    return at ? reinterpret_cast<SensFn>(at)() : 1.0;
}

// the boot logo hook serves both the intro skip and the logo pacing
void HookLogos(bool skip, bool pace)
{
    g_skipIntro = skip;
    g_paceLogos = pace;
    if (!skip && !pace)
        return;
    if (game::At(game::LogoUpdate) &&
        patch::Hook(game::At(game::LogoUpdate), &HookedLogo, reinterpret_cast<void**>(&g_logoOrig)))
        LOGF("[fps] boot logos %s", skip ? "skipped" : "paced");
}

bool g_inputHooked = false;
bool HookInput()
{
    using namespace game;
    if (g_inputHooked)
        return true;
    g_inputHooked = At(PlayerInput) && At(PlayerInput2) &&
                    patch::Hook(At(PlayerInput), &HookedPlayerInput, reinterpret_cast<void**>(&g_playerInputOrig)) &&
                    patch::Hook(At(PlayerInput2), &HookedPlayerInput2, reinterpret_cast<void**>(&g_playerInput2Orig));
    return g_inputHooked;
}

int Init(int rate, bool skipIntro)
{
    if (rate == 60) {
        LOGF("[fps] stock 60");
        HookLogos(skipIntro, false);
        return -1;
    }
    using namespace game;
    const Site need[] = {FrameLimiter, UpdateDelta, FrameCounter, SlowRateMove, LimiterMode};
    for (Site s : need)
        if (!At(s)) {
            LOGF("[fps] disabled: %s not found", Name(s));
            return -1;
        }

    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = static_cast<double>(f.QuadPart);
    g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!g_timer)
        timeBeginPeriod(1);

    // FrameLimiter+0x0A: call present (e8 rel32)
    g_present = reinterpret_cast<PresentFn>(patch::CallTarget(At(FrameLimiter) + 0x0A));

    if (game::Vars().uiFlags) {
        patch::Hook(At(FadeStepA), &HookedFadeStep);
        patch::Hook(At(FadeStepB), &HookedFadeStep);
        patch::Hook(At(FadeStepC), &HookedFadeStepC);
        float* p066 = &g_fade066;
        if (At(UiFadeLoads))
            patch::Write(reinterpret_cast<float**>(At(UiFadeLoads) + 2), p066);
        float* p132 = &g_fade132;
        float* p4 = &g_fade4;
        if (At(UiFade30))
            patch::Write(reinterpret_cast<float**>(At(UiFade30) + 2), p132);
        if (At(UiFade30b))
            patch::Write(reinterpret_cast<float**>(At(UiFade30b) + 2), p4);
        if (At(UiFade30c))
            patch::Write(reinterpret_cast<float**>(At(UiFade30c) + 2), p4);
        size_t fades = 0;
        for (size_t i = 0; i < kFadeCount; ++i) {
            g_fadeScaled[i] = kFades[i].value;
            float* p = &g_fadeScaled[i];
            if (const uintptr_t at = At(kFades[i].site))
                fades += patch::Write(reinterpret_cast<float**>(at + kFades[i].operand), p);
        }
        LOGF("[fps] %zu/%zu menu fade steps scaled", fades, kFadeCount);
    }
    if (g_menuSpeed != 1.0f && At(MenuUpdate) &&
        patch::Hook(At(MenuUpdate), &HookedMenuUpdate, reinterpret_cast<void**>(&g_menuUpdateOrig)))
        LOGF("[menus] menus run %.1fx as fast", g_menuSpeed);
    if (At(MsgAnim) && At(MsgAnimCall)) {
        g_msgAnimFrameCall = At(MsgAnimCall) + 5;
        if (patch::Hook(At(MsgAnim), &HookedMsgAnim, reinterpret_cast<void**>(&g_msgAnimOrig)))
            LOGF("[fps] text scramble paced");
    }
    if (At(MsgTick) && patch::Hook(At(MsgTick), &HookedMsgTick, reinterpret_cast<void**>(&g_msgTickOrig)))
        LOGF("[fps] text typing paced");
    if (At(SubtitleUpdate) &&
        patch::Hook(At(SubtitleUpdate), &HookedSubtitleUpdate, reinterpret_cast<void**>(&g_subtitleOrig)))
        LOGF("[fps] subtitle timing paced");
    if (At(UiFadeUpdate) && patch::Hook(At(UiFadeUpdate), &HookedUiFade, reinterpret_cast<void**>(&g_uiFadeOrig)))
        LOGF("[fps] screen fades paced");
    if (At(FadeCountdown) &&
        patch::Hook(At(FadeCountdown), &HookedFadeCountdown, reinterpret_cast<void**>(&g_fadeCountdownOrig)))
        LOGF("[fps] scripted fades paced");
    if (At(ResultManager)) {
        g_resultHold = reinterpret_cast<int*>(Operand(ResultManager, 0x4E));
        g_resultPlayer = reinterpret_cast<const uintptr_t*>(Operand(ArToggle, 4));
        g_scrManager = reinterpret_cast<const uintptr_t*>(Operand(ScrManager, 1));
        if (patch::Hook(At(ResultManager), &HookedResultManager, reinterpret_cast<void**>(&g_resultManagerOrig)))
            LOGF("[fps] battle result hold paced");
    }
    if (At(ResultUpdate) && patch::Hook(At(ResultUpdate), &HookedResult, reinterpret_cast<void**>(&g_resultOrig)))
        LOGF("[fps] battle result popup paced");
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    HookLogos(skipIntro, true);
    if (At(MashQte) && patch::Hook(At(MashQte), &HookedMash, reinterpret_cast<void**>(&g_mashOrig)))
        LOGF("[fps] button-mash qte paced");
    if (At(MouseDelta)) {
        g_cursor = reinterpret_cast<const float*>(Operand(MouseDelta, 2));
        g_cursorPrev = reinterpret_cast<const float*>(Operand(MouseDelta, 8));
    }
    if (At(CameraSensX) && At(CameraSensY) &&
        patch::Hook(At(CameraSensX), &HookedSensX, reinterpret_cast<void**>(&g_sensXOrig)) &&
        patch::Hook(At(CameraSensY), &HookedSensY, reinterpret_cast<void**>(&g_sensYOrig)))
        LOGF("[fps] player camera turn speed paced");
    if (HookInput()) {
        g_paceActive = true;
        LOGF("[fps] player input windows paced");
    }
    if (At(RepeatSetter)) {
        g_padRepeat.delay = reinterpret_cast<int*>(Operand(RepeatSetter, 9));
        g_padRepeat.interval = reinterpret_cast<int*>(Operand(RepeatSetter, 0x0F));
    }
    if (At(KeyRepeatSetter)) {
        g_keyRepeat.delay = reinterpret_cast<int*>(Operand(KeyRepeatSetter, 9));
        g_keyRepeat.interval = reinterpret_cast<int*>(Operand(KeyRepeatSetter, 0x0F));
    }

    // 0: vsync paces at the refresh rate; otherwise the limiter does, with vsync off
    g_period = rate > 0 ? 1.0 / rate : 0.0;
    const bool ok = patch::Hook(At(FrameLimiter), &HookedLimiter) &&
                    patch::Hook(At(UpdateDelta), &HookedUpdateDelta) &&
                    patch::Hook(At(FrameCounter), &HookedFrameCounter) &&
                    patch::Hook(At(SlowRateMove), &HookedSlowRateMove, reinterpret_cast<void**>(&g_moveOrig));
    if (!ok) {
        LOGF("[fps] hooks FAILED");
        return -1;
    }
    // the effects ask how many frames an update covers (2 in 30 fps scenes); unlocked, one, as in play
    if (At(FramesPerUpdate)) {
        const uint8_t one = 1;
        g_unlockCutscenes = *reinterpret_cast<const uint8_t*>(At(FramesPerUpdate) + 0x17) == 2 &&
                            patch::Write(At(FramesPerUpdate) + 0x17, &one, 1);
        LOGF("[fps] cutscenes %s", g_unlockCutscenes ? "unlocked" : "stay at 30 (patch failed)");
        if (g_unlockCutscenes && At(EventProgress)) {
            const uintptr_t frameCall = At(EventProgress) + 0x27, infoCall = At(EventProgress) + 0x36;
            g_movieFrame = reinterpret_cast<MovieFrameFn>(patch::CallTarget(frameCall));
            g_movieInfo = reinterpret_cast<MovieInfoFn>(patch::CallTarget(infoCall));
            if (patch::Hook(At(EventProgress), &HookedEventClock, reinterpret_cast<void**>(&g_eventClockOrig))) {
                if (patch::RedirectCall(frameCall, &SmoothMovieFrame) && patch::RedirectCall(infoCall, &ScaledMovieInfo))
                    LOGF("[fps] cutscene clock smoothed");
            }
        }
    }
    LOGF("[fps] %s (monitor %d Hz)", rate > 0 ? "limiter on" : "vsync", RefreshRate());
    if (rate > 0)
        LOGF("[fps] target %d", rate);
    return rate > 0 ? static_cast<int>(D3DPRESENT_INTERVAL_IMMEDIATE) : static_cast<int>(D3DPRESENT_INTERVAL_ONE);
}

void SkipResultsOnLeave(bool on) { g_skipResultOnLeave = on; }

void SetMenuSpeed(float speed) { g_menuSpeed = speed; }

void SetInputObserver(void (*observer)(int*))
{
    g_inputObserver = observer;
    if (!HookInput())
        LOGF("[trace] player input routine not found");
}

} // namespace framerate
