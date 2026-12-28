"""emits src/addresses.inc: rva + expected bytes (relocated dwords masked) for every
code site the fix touches. run against the stock exe whenever a target changes.
  python gen_table.py [game exe]      default: $MGRR_EXE, else research/mgrr.exe"""
import os, pathlib, pefile, sys
ROOT = pathlib.Path(__file__).resolve().parent.parent
EXE = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("MGRR_EXE", str(ROOT / "research/mgrr.exe"))
OUT = ROOT / "src/addresses.inc"

# name, va, length
SITES = [
    ("FrameLimiter",   0xF98070, 16),  # waits out the frame period before present
    ("UpdateDelta",    0xE03970, 16),  # slow-rate manager: frame delta in 60 Hz frames
    ("FrameCounter",   0xCA8620, 16),  # ++counter > limit, used by ui timers
    ("SlowRateMove",   0xE087F0, 16),  # slow-rate manager per-frame update
    ("FinalBlit",      0xA3A790, 0x7A),  # render stage 107: internal target -> backbuffer
    ("UiOrtho",        0xCACC90, 16),  # ui system 2d projection
    ("CursorX",        0xCAD4F0, 0x50),
    ("CursorY",        0xCAD560, 0x50),
    ("MtxOrtho",       0xDDCBB0, 12),
    ("SetBackbuffer",  0xFA6660, 12),
    ("ClearTarget",    0xF98B60, 12),
    ("DrawQuad",       0xEB76A0, 16),
    ("FrameEnd",       0xF98E50, 6),
    ("IsWindowed",     0xDF8520, 6),
    ("RenderWidth",    0xF98A90, 6),
    ("RenderHeight",   0xF98AA0, 6),
    ("LimiterMode",    0xF98B30, 6),
    ("CameraAspect",   0xDE5B01, 6),   # fld [16/9] for the 3d projection
    ("CameraAspect2",  0xDA83B8, 6),
    ("CameraProjCall", 0xDE5B18, 5),     # game cameras: call perspective(+0x10, fov, aspect, near, far)
    ("ResTableW",      0xF9B5C7, 6),   # fld [1920.0], first resolution entry
    ("ResTableH",      0xF9B5D6, 6),
    ("ResTableW2",     0xF9BCD2, 6),
    ("ResTableH2",     0xF9BCE8, 6),
    ("OptionSet",      0x9975B0, 16),  # graphics menu: set a row's value (row 1 = resolution)
    ("ResIndexStore",  0x99775B, 6),   # mov [saved resolution index], ebx
    ("ResApply",       0x9977A9, 10),  # or [render requests], 400h: switch to resolution entry 0
    ("SetText",        0xCF9770, 12),  # ui parts: point a string element at a message by name
    ("PlaySound",      0xE5E050, 12),
    ("BootRenderSize", 0xA30EAA, 20),  # boot render size for saved index 5: mov eax,1920 .. mov eax,1080
    ("BootRenderCases",0xA313D4, 24),  # its jump table, one case per saved index
    ("BootWindowSizes",0xA1D681, 0x46),  # boot size per saved resolution index: mov eax,w / mov ecx,h x6
    ("ResetRequest",   0xF9BC3E, 10),  # mov [reset requested], 1
    ("DeviceLost",     0xF99190, 6),   # mov eax, [device lost / reset pending]
    ("Perspective",    0xDDCCC0, 12),  # perspective matrix (out, fovY, aspect, near, far, ...)
    ("ViewFrustum",    0xDE5560, 0x20),  # camera frustum (fov, near, far, aspect as ints 16, 9)
    ("UiManager",      0xA20E80, 6),   # mov ecx, offset ui system
    ("UiCameraEye",    0xCAD430, 12),  # 3d ui camera position, a distance per stock resolution
    ("RepeatSetter",   0xDD9A70, 20),  # sets pad key repeat: delay, interval (frames)
    ("KeyRepeatSetter",0xDD9380, 20),  # sets keyboard key repeat: delay, interval (frames)
    ("FadeStepA",      0xCACF00, 26),  # per-frame menu fade step: 0.066 (0.132 in 30 fps mode)
    ("FadeStepB",      0xCACF20, 26),  # same, second copy
    ("FadeStepC",      0xCACF40, 26),  # per-frame step 0.2 (0.4 in 30 fps mode)
    ("UiFadeLoads",    0xD1E207, 6),   # ui update: fld [0.066]
    ("UiFade30",       0xD1E201, 6),   # ui update: fld [0.132], the 30 fps scene amount
    ("UiFade30b",      0xD1E310, 6),   # fld [0.4], 30 fps scenes
    ("UiFade30c",      0xD1E346, 6),   # fld [0.4], 30 fps scenes
    ("LayoutDraw",     0xCF6B20, 16),  # ui layout: draw every entry (copies its world matrix +0x300)
    ("ParticleMatrix", 0x9D5E00, 0x30),  # effect particle: world x projection (flag 2 = screen space)
    ("PrimSubmit",     0xA30800, 16),  # ui primitive -> render list (thiscall list; prim, priority, sort)
    ("ScreenSlideVt",  0xCB0346, 6),   # mov [esi], offset cUIPrimWorkScreenSlide vftable
    ("LayoutDraw2",    0xCF9000, 16),  # same for the hud's layouts (cdecl, layout is the 9th arg)
    ("MenuUpdate",     0xCE4C50, 16),  # menu screens' shared update (thiscall; state +4, 2 = shown)
    ("LayoutCreate",   0xCCDDA0, 16),  # ui parts: create the parts' layout (owner+0x18)
    ("WorldToScreen",  0xD9FA80, 16),  # camera: world point -> render target pixels
    ("MsgTick",        0xCCEF90, 0x60), # ui message node: per-frame update, typewriter counter
    ("MsgAnim",        0xCCD4B0, 0x20),  # message text: per-character scramble animation, one step per call
    ("MsgAnimCall",    0xCCF0B5, 5),     # its per-frame call from the message node update
    ("SubtitleUpdate", 0xCF80A0, 0x162), # subtitle/codec window: counts its display frames down
    ("ResultManager",  0xD334C0, 0x56),  # battle result display: mov [hold frames], 360 at +0x4C, one off per call
    ("FadeCountdown",  0xEBDCC0, 16),    # screen fade manager: frames left of every fade, one per call
    ("UiFadeUpdate",   0xCD90E0, 16),    # screen fade (cUIFadeParts): frames left +40 of +44, one per call
    ("ResultUpdate",   0xD32E60, 16),    # battle result popup (cResultDispParts): frame-counted steps and timers
    ("CameraSensX",    0xDA7500, 0x20),  # camera turn speed setting, x (used per frame by player code)
    ("CameraSensY",    0xDA7570, 0x20),  # same, y
    ("MouseDelta",     0xA1DD55, 0x17),  # mouse look: fld cursor x; fsub previous x (the cursor feeds a virtual right stick)
    ("MaskDraw",       0xCFB4D0, 0x20),  # ui mask node: clip rect in layout pixels -> globals read as a scissor
    ("MaskRect",       0xCFB671, 0x1A),  # its fstp x, y, w, h
    ("RadarScissor",   0xA20DF2, 5),     # minimap 3d map: call setting its fixed scissor (1004,54 180x180 in 1280x720 units)
    ("RadarUnproject", 0xC2FF1A, 5),     # minimap 3d map: call unprojecting its screen centre (1094,144) to place it
    ("RadarUpdate",    0xC46690, 0x10),  # minimap update: projects the map origin, enemies and objectives to the screen
    ("CameraStick",    0xDB9880, 0x10),  # camera: right stick (pad copy at +0x720) -> turn speed, deadzone, curve, clamp
    ("MousePollCall",  0xA1E8A0, 5),     # call of the directinput mouse poll (it starts with a relative call)
    ("MouseState",     0xDD9763, 5),     # push offset of its DIMOUSESTATE2 buffer (lX, lY unused by the game)
    ("CameraPitchApply", 0xDA90C0, 0x10), # camera: turn the pitch by a speed, eased (accel limit), capped, scaled by distance
    ("CameraYawApply", 0xDA0E40, 0x10),  # same for yaw, eased and scaled by distance
    ("WigBOff",        0xBF1B3E, 0x10),  # cmp eax,2; jnz: wig b infinite energy switched off in blade mode (silentpatch)
    ("WigBOn",         0xBC33B5, 7),     # cmp eax,2; jnz: and only switched on in it
    ("ArAllowedCheck", 0xA9AA5A, 5),     # player input: call status(25 = ar on); ar on in a state that does not allow it -> toggle off
    ("ArAllowedCheck2",0xB93D88, 5),     # the same in the second player input routine (the one raiden runs)
    ("ArAllowedCheck3",0x8A2041, 5),     # and the third
    ("ResultEndCond",  0xC7CE20, 0x1C),  # trigger: wait for the battle result to close (its flag test at +0x11)
    ("ScrManager",     0xC14BB0, 6),     # stage manager getter: mov eax, [manager]
    ("ArToggle",       0xC2C1B0, 8),     # ar mode toggle: mov esi, [player] at +2
    ("ArSprintStart",  0xB8A516, 7),     # sprint start: and [flags], ~40h switches ar mode off
    ("ArSprintEnd",    0xB94FC0, 7),     # sprint end: the same
    ("ArNinjaRun",     0xC2C1E9, 14),    # ar mode toggle: push 9; call status; test; jnz off (off while ninja running)
    ("DeathReload",    0xC29A50, 0x2F),  # player death: result manager at +0x16, call checkpoint reload at +0x2A
    ("FramesPerUpdate", 0x931EA0, 0x23), # frames one update covers: 2 in 30 fps cutscenes (mov eax,2 at +0x16)
    ("EventProgress",  0xE70D10, 0x60),  # cutscene clock: frame of its movie/audio stream (call +0x27) / frame count (call +0x36)
    ("LogoUpdate",     0xA49B60, 0x20),  # boot logos: fade in/hold/out by 1/60 per call
    ("PartsFlag",      0x8F1600, 0x10),  # set a flag on an object's parts (this unchecked by callers)
    ("MovieDraw",      0xA3BF60, 0x20),  # movie quad: rect in 1280x720 units, negative = full size / centred
    ("MashQte",        0x6119C0, 0x20),  # button-mash finishing qte: frames elapsed and meter drain per call
    ("PlayerInput",    0xA9A4C0, 0x30),  # player: pad copy, input buffers count down per frame
    ("PlayerInput2",   0xB93790, 0x30),  # same routine for the dlc player
]

# per-frame menu/ui accumulators (fld [this+N]; fadd|fsub [const]; fstp [this+N]) found by
# tools/fadescan.py: name, va, length, operand offset, constant
FADES = []
for i, l in enumerate(open(ROOT / "tools/data/fadesites.txt")):
    va, off, const, value, _ = l.split()
    FADES.append(("Fade%02d" % i, int(va, 16), 6, int(off), float(value)))
SITES += [(n, va, ln) for n, va, ln, _, _ in FADES]
SITES.append(("AnimRequest", 0xAA4080, 13))  # player: request an animation by id (trace only)

pe = pefile.PE(EXE)
base = pe.OPTIONAL_HEADER.ImageBase
relocs = set()
for blk in pe.DIRECTORY_ENTRY_BASERELOC:
    for e in blk.entries:
        if e.type == 3:
            relocs.add(e.rva)
data = pe.get_memory_mapped_image()

lines = ["// generated by tools/gen_table.py - do not edit"]
for name, va, n in SITES:
    rva = va - base
    b = data[rva:rva + n]
    mask = bytearray(b"\xff" * n)
    for r in relocs:
        for k in range(4):
            if 0 <= r + k - rva < n:
                mask[r + k - rva] = 0
    hexb = ",".join("0x%02x" % x for x in b)
    hexm = ",".join("0x%02x" % x for x in mask)
    lines.append('SITE(%s, 0x%x, %d, (%s), (%s))' % (name, rva, n, hexb, hexm))
OUT.write_text("\n".join(lines) + "\n", newline="\n")
print("wrote", OUT, len(SITES), "sites")
fl = ["// generated by tools/gen_table.py - do not edit"]
def flit(v):
    t = "%.9g" % v
    return t + ("f" if "." in t or "e" in t else ".0f")
fl += ["FADE(%s, %d, %s)" % (n, off, flit(v)) for n, va, ln, off, v in FADES]
OUT.with_name("fades.inc").write_text("\n".join(fl) + "\n", newline="\n")
