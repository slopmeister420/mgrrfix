"""MGRR .mcd message database: parse and dump.
header: msgs, symbols, glyphs, fonts, events  (offset, count) pairs"""
import struct, sys


def name_hash(s):
    import zlib
    return zlib.crc32(s.lower().encode()) & 0x7FFFFFFF


class Mcd:
    def __init__(self, b):
        self.b = b
        h = struct.unpack_from("<10I", b, 0)
        self.msg_off, self.msg_n, self.sym_off, self.sym_n, self.gl_off, self.gl_n, \
            self.font_off, self.font_n, self.ev_off, self.ev_n = h
        self.symbols = [struct.unpack_from("<HHI", b, self.sym_off + 8 * i) for i in range(self.sym_n)]
        self.events = [struct.unpack_from("<II", b, self.ev_off + 8 * i) for i in range(self.ev_n)]

    def message(self, i):
        b = self.b
        par_off, par_n, seq, ev = struct.unpack_from("<4I", b, self.msg_off + 16 * i)
        pars = []
        for p in range(par_n):
            line_off, line_n, a, c, font = struct.unpack_from("<4IH", b, par_off + 20 * p)
            lines = []
            for l in range(line_n):
                lo, pad, n, w, below, horiz = struct.unpack_from("<6I", b, line_off + 24 * l)
                codes = struct.unpack_from("<%dH" % n, b, lo)
                lines.append(dict(off=lo, pad=pad, n=n, w=w, below=below, horiz=horiz, codes=codes))
            pars.append(dict(lines=lines, a=a, c=c, font=font))
        return dict(seq=seq, ev=ev, pars=pars)

    def line_text(self, off):
        """glyph, kerning pairs; 0x8001 font = space; 0x8000 ends the line"""
        g2c = {}
        for f, ch, g in self.symbols:
            g2c.setdefault(g, chr(ch))
        out = ""
        while True:
            c, k = struct.unpack_from("<HH", self.b, off)
            if c == 0x8000:
                return out
            if c == 0x8001:
                out += " "
            elif c < 0x8000:
                out += g2c.get(c, "?")
            else:
                out += "<%04x>" % c
            off += 4

    def find(self, name):
        h = name_hash(name)
        for e, idx in self.events:
            if e == h:
                return idx
        return None


if __name__ == "__main__":
    m = Mcd(open(sys.argv[1], "rb").read())
    names = sys.argv[2:]
    print("msgs %d symbols %d glyphs %d fonts %d events %d" % (m.msg_n, m.sym_n, m.gl_n, m.font_n, m.ev_n))
    for nm in names:
        i = m.find(nm)
        print(nm, "->", i)
        if i is None:
            continue
        msg = m.message(i)
        for p in msg["pars"]:
            for l in p["lines"]:
                print("   ", {k: v for k, v in l.items() if k != "codes"}, repr(m.line_text(l["off"])))
            print("   par", p["a"], p["c"], p["font"])
