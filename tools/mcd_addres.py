"""reference for the plugin's label injection: appends "WxH" messages to an .mcd using the glyphs
of an existing resolution label, then re-reads the result.
  python mcd_addres.py <messoption.mcd> [out.mcd]"""
import struct, sys
from mcd import Mcd, name_hash

TEMPLATE = "OPTION_SEL_35"  # "1920x1080"


def add_labels(b, labels):
    m = Mcd(b)
    t = m.find(TEMPLATE)
    par_off = struct.unpack_from("<I", b, m.msg_off + 16 * t)[0]
    par = bytearray(b[par_off:par_off + 20])
    font = struct.unpack_from("<H", par, 16)[0]
    line_off = struct.unpack_from("<I", par, 0)[0]
    line = bytearray(b[line_off:line_off + 24])
    glyph = {chr(s[1]): s[2] for s in m.symbols if s[0] == font}
    if any(c not in glyph for c in "0123456789x(:)"):
        return None

    out = bytearray(b)
    msgs = [bytearray(b[m.msg_off + 16 * i:m.msg_off + 16 * i + 16]) for i in range(m.msg_n)]
    events = list(m.events)
    seq = max(struct.unpack_from("<I", x, 8)[0] for x in msgs) + 1
    for k, (name, text) in enumerate(labels):
        while len(out) % 4:
            out.append(0)
        letters = len(out)
        for c in text:
            out += struct.pack("<HH", 0x8001, font) if c == " " else struct.pack("<HH", glyph[c], 0)
        out += struct.pack("<H", 0x8000)
        while len(out) % 4:
            out.append(0)
        lo = len(out)
        struct.pack_into("<IIII", line, 0, letters, 0, len(text), len(text) + 1)
        out += line
        po = len(out)
        struct.pack_into("<II", par, 0, lo, 1)
        out += par
        h = name_hash(name)
        msgs.append(bytearray(struct.pack("<4I", po, 1, seq + k, h)))
        events.append((h, len(msgs) - 1))
    while len(out) % 4:
        out.append(0)
    msg_off = len(out)
    for x in msgs:
        out += x
    ev_off = len(out)
    for h, i in sorted(events):
        out += struct.pack("<II", h, i)
    struct.pack_into("<II", out, 0, msg_off, len(msgs))
    struct.pack_into("<II", out, 32, ev_off, len(events))
    return bytes(out)


if __name__ == "__main__":
    b = open(sys.argv[1], "rb").read()
    labels = [("MGRRFIX_RES_%02d" % i, t) for i, t in enumerate(["3440x1440 (21:9)", "2560x1080 (21:9)", "640x480 (4:3)"])]
    nb = add_labels(b, labels)
    assert nb, "glyphs missing"
    m = Mcd(nb)
    g2c = {s[2]: chr(s[1]) for s in m.symbols}
    bad = 0
    for name, text in labels + [(TEMPLATE, "1920x1080 (16:9)")]:
        i = m.find(name)
        got = m.line_text(m.message(i)["pars"][0]["lines"][0]["off"])
        bad += got != text
        print(name, i, repr(got), "ok" if got == text else "MISMATCH")
    # every old message resolves to the same index and text
    old = Mcd(b)
    for h, i in old.events:
        j = [x for e, x in m.events if e == h]
        bad += j != [i]
    print("old events kept" if not bad else "FAIL")
    print("size", len(b), "->", len(nb))
    if len(sys.argv) > 2:
        open(sys.argv[2], "wb").write(nb)
