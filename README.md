# MGRRFix

Fixes for METAL GEAR RISING: REVENGEANCE (Steam, PC).

- **Frame rate unlock** at the right game speed, in-game cutscenes included.
- **Borderless**: the game's fullscreen becomes a borderless window on the monitor.
- **Ultrawide and 16:10**: the picture fills the screen, with a wider field of view on wide screens.
  Menus stay 16:9 in the centre instead of being stretched, the HUD moves out to the screen edges.
- **Any resolution**: the resolution option lists every mode your monitor supports, with its aspect
  ratio (as the NVIDIA Shield / GRID build of the game does), instead of six fixed ones up to 1080p.
- **SDL controllers**: any controller SDL3 supports (DualSense, DualShock 4, Switch Pro, 8BitDo, ...)
  plays as an Xbox pad, rumble included.
- **Mouse look**: the camera follows the mouse directly instead of an emulated right stick.
- **Gameplay**: retrying after a death keeps S rank reachable, AR mode stays on while sprinting,
  battle barriers drop as soon as the result appears (run past them to skip it), Infinite Wig B
  works as described, menus run twice as fast. Each can be switched off.

## Install

Download the zip from [Releases](https://github.com/slopmeister420/mgrrfix/releases).

Copy `MGRRFix.asi` and `dinput8.dll` next to `METAL GEAR RISING REVENGEANCE.exe`.
`dinput8.dll` is Ultimate ASI Loader (x86); skip it if you already use it. Its default settings
work, no `dinput8.ini` needed.
`MGRRFix.ini` is written on first launch. Needs the
[Visual C++ x86 runtime](https://aka.ms/vs/17/release/vc_redist.x86.exe).

Uninstall: delete those two files (and `MGRRFix.ini`, `MGRRFix.log`).

## Settings (`MGRRFix.ini`)

| key | default | |
|---|---|---|
| `FrameRate` | `0` | `0` = vsync at the monitor's refresh rate, `N` = cap at N fps (vsync off), `60` = stock. In-game cutscenes (30 fps at stock) take the rate too |
| `Borderless` | `1` | fullscreen as a borderless window |
| `Ultrawide` | `1` | fill screens that are not 16:9, HUD and menus kept in shape |
| `HudEdges` | `1` | with `Ultrawide`: HUD at the screen edges, screen overlays cover the whole screen |
| `ResolutionList` | `1` | every display mode in the resolution option |
| `ResolutionWidth/Height` | `0` | the mode picked in the menu (set by the game; `0` = desktop) |
| `SkipIntro` | `0` | skip the logos at startup |
| `FixWigB` | `1` | Infinite Wig B works outside blade mode as described ([SilentPatchMGR](https://github.com/CookiePLMonster/SilentPatchMGR)'s fix) |
| `RetryKeepsRank` | `1` | retrying after a death keeps S rank reachable, as restarting from the pause menu does |
| `ArWhileSprinting` | `1` | AR mode (d-pad up) stays on while sprinting |
| `BarriersAtResults` | `1` | battle barriers drop as soon as the battle result appears, and running on past them skips it |
| `FasterMenus` | `1` | menu screens (pause, title, options, chapter select, results...) run twice as fast; needs `FrameRate` other than `60` |
| `MouseLook` | `1` | the camera turns by mouse movement instead of an emulated right stick |
| `MouseSensitivity` | `1.0` | mouse look speed, on top of the in-game camera speed |
| `SDLInput` | `1` | SDL3 for controllers |
| `Log` | `0` | write `MGRRFix.log` |

## Notes

- The chosen resolution is the internal render size. With `Ultrawide=1` on a wide screen any mode
  fills the screen at the correct shape; otherwise only modes of the desktop's shape are offered.
- Without `Borderless` the game uses exclusive fullscreen at 60 Hz, which caps the frame rate.
- Every code location is checked against the expected bytes before use; on a different build of
  the exe the affected feature switches itself off (see `MGRRFix.log` with `Log=1`).

## Building

Clone with `--recurse-submodules`, then `.\build.ps1` (CMake, Visual Studio with C++). It downloads
the other dependencies, builds, checks every code site against the game exe
offline when the game is found (`-GameDir`), checks the menu label builder against the game's option text in every
language (`mcdtest` + `tools\mcd_check.py`, when `research\ui` holds the extracted files), and
packages `dist\MGRRFix`. `-Deploy` copies the package into the game folder.

Pushing a `v*` tag makes GitHub Actions build and publish a release.

Uses [libmem](https://github.com/rdbo/libmem) (AGPL-3.0, linked statically), [SDL3](https://libsdl.org) (zlib) and
[Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (MIT).
MGRRFix is licensed under the [AGPL-3.0](LICENSE).
