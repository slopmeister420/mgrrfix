// Guards against game crashes, and gameplay bug fixes.
//
// The end of the Samuel fight walks the stage's entities and sets a flag on the parts of two of them
// without checking that the parts object exists; when it does not, the game crashes. The helper
// it calls now does nothing for a missing object.
//
// Infinite Wig B is meant to give infinite fuel cell energy outside blade mode only; the game
// switches it off in blade mode and only enables it in there. Both checks are skipped
// (SilentPatchMGR's FixWigB).
//
// Retrying after a death kept the failed attempt's battle time and damage, so the battle could
// no longer reach S rank; restarting from the pause menu resets them. A death now resets them
// the same way.
//
// AR mode (d-pad up) switched itself off while sprinting; it now stays on.
//
// The area scripts waited for the battle result to close (about 6 s) before dropping the battle
// barriers; they now go on as soon as it appears, so you can run on while it is shown.

#include "crashfix.h"

#include <windows.h>
#include "game.h"
#include "log.h"
#include "patch.h"

namespace crashfix {
namespace {

using PartsFlagFn = int(__fastcall*)(void* parts, void*, int flag);
PartsFlagFn g_partsFlagOrig;

int __fastcall HookedPartsFlag(void* parts, void* edx, int flag)
{
    if (!parts)
        return 0;
    return g_partsFlagOrig(parts, edx, flag);
}

// the battle result manager; vtable +0x18 restores the battle record from the checkpoint, which
// the pause menu's restart does before it reloads
void** g_resultManager = nullptr;
using ReloadFn = int(__fastcall*)(void* save, void*, int mode, int arg);
ReloadFn g_reloadOrig;

int __fastcall HookedDeathReload(void* save, void* edx, int mode, int arg)
{
    if (void* mgr = *g_resultManager) {
        using RestoreFn = void(__fastcall*)(void* mgr, void*);
        (*reinterpret_cast<RestoreFn**>(mgr))[6](mgr, nullptr);
    }
    return g_reloadOrig(save, edx, mode, arg);
}

// the player's input routine switches ar mode off while the current action does not allow it, and
// sprinting, and the slowdown after it, do not; there it reads as off, from the sprint until the
// player is back in an action that allows ar (or 1.5 s have passed)
using StatusFn = int(__cdecl*)(unsigned bit);
StatusFn g_gameStatus, g_sceneStatus;
const uintptr_t* g_player = nullptr;
ULONGLONG g_sprintGraceUntil = 0;

int __cdecl ArOnUnlessSprinting(unsigned bit)
{
    constexpr unsigned kStaNinjaRun = 9;
    constexpr ULONGLONG kGraceMs = 1500;
    const ULONGLONG now = GetTickCount64();
    if (g_sceneStatus(kStaNinjaRun)) {
        g_sprintGraceUntil = now + kGraceMs;
        return 0;
    }
    if (now < g_sprintGraceUntil) {
        const uintptr_t player = g_player ? *g_player : 0;
        const bool allowed = player && *reinterpret_cast<const int*>(player + 0x53EC) != 0;
        if (!allowed)
            return 0;
        g_sprintGraceUntil = 0;
    }
    return g_gameStatus(bit);
}

} // namespace

void Init(bool fixWigB, bool retryRank, bool arWhileSprinting, bool barriersAtResults)
{
    using namespace game;
    if (fixWigB && At(WigBOff) && At(WigBOn)) {
        const uint8_t jmp = 0xEB;
        if (patch::Write(At(WigBOff) + 3, &jmp, 1) && patch::Write(At(WigBOn) + 3, &jmp, 1))
            LOGF("[fix] infinite wig b fixed");
    }
    if (arWhileSprinting && At(ArNinjaRun)) {
        const uint8_t nops[7] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
        bool ok = patch::Write(At(ArNinjaRun) + 12, nops, 2);
        if (At(ArSprintStart))
            ok &= patch::Write(At(ArSprintStart), nops, 7);
        if (At(ArSprintEnd))
            ok &= patch::Write(At(ArSprintEnd), nops, 7);
        g_sceneStatus = reinterpret_cast<StatusFn>(patch::CallTarget(At(ArNinjaRun) + 2));
        g_player = reinterpret_cast<const uintptr_t*>(Operand(ArToggle, 4));
        const Site checks[] = {ArAllowedCheck, ArAllowedCheck2, ArAllowedCheck3};
        for (Site check : checks) {
            if (!At(check))
                continue;
            const uintptr_t old = patch::RedirectCall(At(check), &ArOnUnlessSprinting);
            g_gameStatus = old ? reinterpret_cast<StatusFn>(old) : g_gameStatus;
            ok &= old != 0;
        }
        if (ok)
            LOGF("[fix] ar mode stays on while sprinting");
    }
    if (barriersAtResults && At(ResultEndCond)) {
        const uint8_t done[10] = {0xB8, 0x01, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90}; // mov eax, 1
        if (patch::Write(At(ResultEndCond) + 0x11, done, sizeof(done)))
            LOGF("[fix] battle barriers drop when the result appears");
    }
    if (retryRank && At(DeathReload)) {
        g_resultManager = reinterpret_cast<void**>(Operand(DeathReload, 0x16));
        g_reloadOrig = reinterpret_cast<ReloadFn>(patch::RedirectCall(At(DeathReload) + 0x2A, &HookedDeathReload));
        if (g_reloadOrig)
            LOGF("[fix] retrying after a death resets the battle rank like a checkpoint restart");
    }
    if (At(PartsFlag) && patch::Hook(At(PartsFlag), &HookedPartsFlag, reinterpret_cast<void**>(&g_partsFlagOrig)))
        LOGF("[crashfix] end of the samuel fight guarded");
}

} // namespace crashfix
