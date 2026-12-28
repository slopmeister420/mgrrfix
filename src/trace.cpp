#include "trace.h"

#include "framerate.h"
#include "game.h"
#include "log.h"
#include "patch.h"

#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

namespace trace {
namespace {

// the engine pad the input routine copies from (player 1, 48 bytes: held, pressed, released, repeat, lx ly rx ry)
constexpr uintptr_t kPad1 = 0x1B7B910;

struct ScriptFrame {
    uint32_t held;
    float lx, ly, rx, ry;
};

bool g_on = false;
bool g_recording = false;
bool g_f8Prev = false;
FILE* g_out = nullptr;
int g_frame = 0;
int g_files = 0;
std::vector<ScriptFrame> g_script;
uint32_t g_prevHeld = 0;

int* g_lastPl = nullptr;
int g_lastAnim = -1;
int g_lastAnimFrame = -1;

using AnimRequestFn = int(__fastcall*)(void*, void*, int, int, float, float, int, float, int);
AnimRequestFn g_animOrig = nullptr;
using MotionFrameFn = float(__thiscall*)(void*, int);
const MotionFrameFn kMotionFrame = reinterpret_cast<MotionFrameFn>(0xA959F0);

// requestAnimationByMap (sub_AA4080): remember raiden's last request
int __fastcall HookedAnimRequest(void* self, void* edx, int id, int a3, float a4, float a5, int a6, float a7, int a8)
{
    if (g_recording && self == g_lastPl) {
        g_lastAnim = id;
        g_lastAnimFrame = g_frame;
    }
    return g_animOrig(self, edx, id, a3, a4, a5, a6, a7, a8);
}

bool LoadScript(const char* path)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") || !f)
        return false;
    // one line per game frame: held(hex) lx ly rx ry ; sticks in engine units (+-1000)
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n')
            continue;
        ScriptFrame s{};
        if (sscanf_s(line, "%x %f %f %f %f", &s.held, &s.lx, &s.ly, &s.rx, &s.ry) >= 1)
            g_script.push_back(s);
    }
    fclose(f);
    return true;
}

void Start()
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (char* s = strrchr(path, '\\'))
        *(s + 1) = 0;
    char name[64];
    snprintf(name, sizeof(name), "MGRRFix_trace_%03d.csv", g_files++);
    strcat_s(path, name);
    if (fopen_s(&g_out, path, "w") || !g_out) {
        LOGF("[trace] cannot write %s", path);
        return;
    }
    fprintf(g_out, "frame,held,pressed,lx,ly,rx,ry,action,rno1,anim,anim_at,motion_frame,px,py,pz,rx_,ry_,rz_,vx,vy,vz,flags0,flags1,hp\n");
    g_frame = 0;
    g_prevHeld = 0;
    g_lastAnim = -1;
    g_recording = true;
    LOGF("[trace] recording %s%s", path, g_script.empty() ? "" : " with the script");
}

void Stop()
{
    g_recording = false;
    if (g_out) {
        fclose(g_out);
        g_out = nullptr;
    }
    LOGF("[trace] stopped after %d frames", g_frame);
}

void Record(int* pl)
{
    const float* f = reinterpret_cast<const float*>(pl);
    const char* b = reinterpret_cast<const char*>(pl);
    auto fl = [&](int byteOff) { return *reinterpret_cast<const float*>(b + byteOff); };
    auto dw = [&](int byteOff) { return *reinterpret_cast<const int*>(b + byteOff); };
    float mf = 0.0f;
    __try {
        mf = kMotionFrame(pl, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        mf = -1.0f;
    }
    fprintf(g_out, "%d,%08x,%08x,%.1f,%.1f,%.1f,%.1f,%d,%d,%d,%d,%.3f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%08x,%08x,%d\n",
            g_frame, pl[830], pl[831], f[834], f[835], f[836], f[837], pl[390], pl[391], g_lastAnim, g_lastAnimFrame, mf,
            fl(0x50), fl(0x54), fl(0x58), fl(0x90), fl(0x94), fl(0x98), fl(0x890), fl(0x894), fl(0x898), pl[484], pl[485],
            dw(0x870));
}

} // namespace

void Init(bool enabled, const char* script)
{
    g_on = enabled;
    if (!enabled)
        return;
    if (script && script[0] && !LoadScript(script))
        LOGF("[trace] script %s not readable", script);
    if (!g_script.empty())
        LOGF("[trace] script: %zu frames", g_script.size());
    if (game::At(game::AnimRequest) &&
        patch::Hook(game::At(game::AnimRequest), &HookedAnimRequest, reinterpret_cast<void**>(&g_animOrig)))
        LOGF("[trace] animation requests hooked");
    framerate::SetInputObserver(&OnInput);
    LOGF("[trace] ready: F8 starts / stops");
}

void OnInput(int* pl)
{
    if (!g_on)
        return;
    g_lastPl = pl;
    const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    if (f8 && !g_f8Prev)
        g_recording ? Stop() : Start();
    g_f8Prev = f8;
    if (!g_recording || !g_out)
        return;
    // the state of the frame that just ended, then this frame's scripted pad
    if (g_frame > 0)
        Record(pl);
    if (!g_script.empty()) {
        if (g_frame >= static_cast<int>(g_script.size())) {
            Stop();
            return;
        }
        const ScriptFrame& s = g_script[g_frame];
        uint32_t* pad = reinterpret_cast<uint32_t*>(kPad1);
        float* padf = reinterpret_cast<float*>(kPad1);
        pad[0] = s.held;
        pad[1] = s.held & ~g_prevHeld;
        pad[2] = g_prevHeld & ~s.held;
        pad[3] = pad[1];
        padf[4] = s.lx;
        padf[5] = s.ly;
        padf[6] = s.rx;
        padf[7] = s.ry;
        g_prevHeld = s.held;
    }
    ++g_frame;
}

} // namespace trace
