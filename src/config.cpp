#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace config {
namespace {

Settings g_settings;
char g_ini[MAX_PATH] = "";

const char kDefaults[] =
    "[Fix]\r\n"
    "; frame rate cap: 0 = monitor refresh rate, 60 = stock. game speed stays correct\r\n"
    "FrameRate=0\r\n"
    "\r\n"
    "; fullscreen runs as a borderless window\r\n"
    "Borderless=1\r\n"
    "\r\n"
    "; fills wide screens: no pillarbox, wider field of view, hud in a centred 16:9 area\r\n"
    "Ultrawide=1\r\n"
    "\r\n"
    "; with Ultrawide: hud moves out to the screen edges, screen overlays cover the whole screen\r\n"
    "HudEdges=1\r\n"
    "\r\n"
    "; the resolution option lists every mode the monitor supports\r\n"
    "ResolutionList=1\r\n"
    "\r\n"
    "; render size of the top resolution slot, set by the menu: 0 = desktop size\r\n"
    "ResolutionWidth=0\r\n"
    "ResolutionHeight=0\r\n"
    "\r\n"
    "; skip the logos at startup\r\n"
    "SkipIntro=0\r\n"
    "\r\n"
    "; infinite wig b gives infinite energy outside blade mode, as described (silentpatch's fix)\r\n"
    "FixWigB=1\r\n"
    "\r\n"
    "; retrying after a death keeps s rank reachable, like restarting from the pause menu\r\n"
    "RetryKeepsRank=1\r\n"
    "\r\n"
    "; ar mode (d-pad up) stays on while sprinting\r\n"
    "ArWhileSprinting=1\r\n"
    "\r\n"
    "; the battle barriers drop as soon as the battle result appears, and running on skips it\r\n"
    "BarriersAtResults=1\r\n"
    "\r\n"
    "; menu animations (screens sliding in, fades, the cursor) run twice as fast\r\n"
    "FasterMenus=1\r\n"
    "\r\n"
    "; keyboard and mouse: the camera turns by mouse movement (stock emulates the right stick)\r\n"
    "MouseLook=1\r\n"
    "\r\n"
    "; mouse look speed, on top of the in-game camera speed setting\r\n"
    "MouseSensitivity=1.0\r\n"
    "\r\n"
    "; any controller SDL supports plays as an xbox pad\r\n"
    "SDLInput=1\r\n"
    "\r\n"
    "; write MGRRFix.log\r\n"
    "Log=0\r\n";

// keys of earlier versions that no longer exist
const char* const kRetired[] = {"UnlockCutscenes"};

// writes the ini in the current layout when it is missing, lacks a current key or holds a retired
// one, keeping the user's values and any other keys the layout does not know
void Upgrade(const char* ini)
{
    std::string out, keys;
    bool missing = false;
    char value[256];
    for (const char* line = kDefaults; *line;) {
        const char* end = strstr(line, "\r\n");
        std::string l(line, end);
        line = end + 2;
        const size_t eq = l.find('=');
        if (!l.empty() && l[0] != ';' && l[0] != '[' && eq != std::string::npos) {
            const std::string key = l.substr(0, eq);
            keys += "|" + key + "|";
            if (GetPrivateProfileStringA("Fix", key.c_str(), "\x01", value, sizeof(value), ini) && value[0] != 1)
                l = key + "=" + value;
            else
                missing = true;
        }
        out += l + "\r\n";
    }
    char probe[8];
    for (const char* key : kRetired)
        if (GetPrivateProfileStringA("Fix", key, "", probe, sizeof(probe), ini))
            missing = true;
    if (!missing)
        return;

    std::vector<char> section(32768);
    GetPrivateProfileSectionA("Fix", section.data(), static_cast<DWORD>(section.size()), ini);
    for (const char* kv = section.data(); *kv; kv += strlen(kv) + 1) {
        const char* eq = strchr(kv, '=');
        const auto retired = [&] {
            for (const char* key : kRetired)
                if (std::string(kv, eq) == key)
                    return true;
            return false;
        };
        if (eq && keys.find("|" + std::string(kv, eq) + "|") == std::string::npos && !retired())
            out += std::string(kv) + "\r\n";
    }

    FILE* f = nullptr;
    if (fopen_s(&f, ini, "wb") == 0 && f) {
        fwrite(out.data(), 1, out.size(), f);
        fclose(f);
    }
}

} // namespace

const Settings& Load(HMODULE self)
{
    char* ini = g_ini;
    GetModuleFileNameA(self, ini, MAX_PATH);
    if (char* dot = strrchr(ini, '.'))
        strcpy_s(dot, ini + MAX_PATH - dot, ".ini");

    Upgrade(ini);

    auto get = [&](const char* key, int def) {
        return static_cast<int>(GetPrivateProfileIntA("Fix", key, def, ini));
    };
    g_settings.frameRate = get("FrameRate", 0);
    g_settings.borderless = get("Borderless", 1) != 0;
    g_settings.ultrawide = get("Ultrawide", 1) != 0;
    g_settings.hudEdges = get("HudEdges", 1) != 0;
    g_settings.resolutionList = get("ResolutionList", 1) != 0;
    g_settings.resolutionW = get("ResolutionWidth", 0);
    g_settings.resolutionH = get("ResolutionHeight", 0);
    g_settings.sdlInput = get("SDLInput", 1) != 0;
    g_settings.skipIntro = get("SkipIntro", 0) != 0;
    g_settings.mouseLook = get("MouseLook", 1) != 0;
    g_settings.fixWigB = get("FixWigB", 1) != 0;
    g_settings.retryRank = get("RetryKeepsRank", 1) != 0;
    g_settings.arWhileSprinting = get("ArWhileSprinting", 1) != 0;
    g_settings.barriersAtResults = get("BarriersAtResults", 1) != 0;
    g_settings.fasterMenus = get("FasterMenus", 1) != 0;
    char sens[32];
    GetPrivateProfileStringA("Fix", "MouseSensitivity", "1.0", sens, sizeof(sens), ini);
    const float s = static_cast<float>(atof(sens));
    g_settings.mouseSensitivity = s > 0.0f ? s : 1.0f;
    g_settings.log = get("Log", 0) != 0;
    // undocumented: per-frame player trace (F8) and scripted pad replay
    g_settings.trace = get("Trace", 0) != 0;
    GetPrivateProfileStringA("Fix", "TraceScript", "", g_settings.traceScript, sizeof(g_settings.traceScript), ini);
    return g_settings;
}

void SaveResolution(int w, int h)
{
    if (!g_ini[0])
        return;
    char v[16];
    snprintf(v, sizeof(v), "%d", w);
    WritePrivateProfileStringA("Fix", "ResolutionWidth", v, g_ini);
    snprintf(v, sizeof(v), "%d", h);
    WritePrivateProfileStringA("Fix", "ResolutionHeight", v, g_ini);
}

} // namespace config
