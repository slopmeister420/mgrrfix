"""minimal CRI CPK (+ CRILAYLA) and Platinum DAT reader.
  python cpk.py list <cpk> [filter]
  python cpk.py get <cpk> <name> <out>
  python cpk.py dat <dat> [out dir]      list / extract a DAT archive"""
import struct, sys, os


def utf_table(buf, at):
    assert buf[at:at + 4] == b"@UTF", "not a @UTF table"
    size = struct.unpack_from(">I", buf, at + 4)[0]
    t = buf[at + 8:at + 8 + size]
    _, rows_off, str_off, data_off, name_off, ncols, row_len, nrows = struct.unpack_from(">HHIIIHHI", t, 0)

    def string(o):
        e = t.index(b"\0", str_off + o)
        return t[str_off + o:e].decode("ascii", "replace")

    cols, p = [], 0x18
    for _ in range(ncols):
        flags = t[p]
        name = string(struct.unpack_from(">I", t, p + 1)[0])
        p += 5
        const = None
        if flags & 0xF0 == 0x30:
            const, p = _value(t, p, flags & 0x0F, string, data_off)
        cols.append((name, flags, const))
    rows = []
    for r in range(nrows):
        p = rows_off + r * row_len
        row = {}
        for name, flags, const in cols:
            st = flags & 0xF0
            if st == 0x50:
                row[name], p = _value(t, p, flags & 0x0F, string, data_off)
            elif st == 0x30:
                row[name] = const
            else:
                row[name] = None
        rows.append(row)
    return rows


def _value(t, p, typ, string, data_off):
    fmt = {0: ">B", 1: ">b", 2: ">H", 3: ">h", 4: ">I", 5: ">i", 6: ">Q", 7: ">q", 8: ">f"}
    if typ in fmt:
        v = struct.unpack_from(fmt[typ], t, p)[0]
        return v, p + struct.calcsize(fmt[typ])
    if typ == 0xA:
        return string(struct.unpack_from(">I", t, p)[0]), p + 4
    if typ == 0xB:
        o, n = struct.unpack_from(">II", t, p)
        return (data_off + o, n), p + 8
    raise ValueError("utf type %x" % typ)


def crilayla(src):
    assert src[:8] == b"CRILAYLA"
    usize, hsize = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[:0x100] = src[0x10 + hsize:0x10 + hsize + 0x100]
    data = src[0x10:0x10 + hsize]
    # bit reader runs backwards from the end of the compressed block
    pos = len(data) - 1
    bits = 0
    nbits = 0

    def get(n):
        nonlocal pos, bits, nbits
        v = 0
        while n:
            if nbits == 0:
                bits = data[pos]
                pos -= 1
                nbits = 8
            take = min(n, nbits)
            v = (v << take) | ((bits >> (nbits - take)) & ((1 << take) - 1))
            nbits -= take
            n -= take
        return v

    w = usize - 1
    end = 0
    while w >= end:
        if get(1):
            back = get(13) + 3
            length = 3
            for lv in (2, 3, 5, 8):
                x = get(lv)
                length += x
                if x != (1 << lv) - 1:
                    break
            else:
                while True:
                    x = get(8)
                    length += x
                    if x != 255:
                        break
            for _ in range(length):
                out[0x100 + w] = out[0x100 + w + back]
                w -= 1
        else:
            out[0x100 + w] = get(8)
            w -= 1
    return bytes(out[:usize + 0x100])


class Cpk:
    def __init__(self, path):
        self.f = open(path, "rb")
        head = self.f.read(0x800)
        assert head[:4] == b"CPK "
        hdr = utf_table(head, 0x10)[0]
        toc_off, content_off = hdr["TocOffset"], hdr["ContentOffset"]
        self.f.seek(toc_off)
        toc = self.f.read(16 + 8)
        tsize = struct.unpack_from(">I", toc, 16 + 4)[0]
        self.f.seek(toc_off + 16)
        tbuf = self.f.read(tsize + 8)
        base = min(toc_off, content_off)
        self.files = {}
        for r in utf_table(tbuf, 0):
            name = (r["DirName"] + "/" if r.get("DirName") else "") + r["FileName"]
            self.files[name] = (r["FileOffset"] + base, r["FileSize"], r["ExtractSize"])

    def read(self, name):
        off, size, xsize = self.files[name]
        self.f.seek(off)
        b = self.f.read(size)
        if size != xsize and b[:8] == b"CRILAYLA":
            b = crilayla(b)
        return b


def dat(buf):
    assert buf[:4] == b"DAT\0", buf[:4]
    n, pos_off, ext_off, names_off, sizes_off = struct.unpack_from("<IIIII", buf, 4)
    namelen = struct.unpack_from("<I", buf, names_off)[0]
    out = []
    for i in range(n):
        p = struct.unpack_from("<I", buf, pos_off + 4 * i)[0]
        s = struct.unpack_from("<I", buf, sizes_off + 4 * i)[0]
        nm = buf[names_off + 4 + i * namelen:names_off + 4 + (i + 1) * namelen].split(b"\0")[0].decode()
        out.append((nm, buf[p:p + s]))
    return out


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "list":
        c = Cpk(sys.argv[2])
        flt = sys.argv[3] if len(sys.argv) > 3 else ""
        for k, v in sorted(c.files.items()):
            if flt in k:
                print(k, v)
    elif cmd == "get":
        c = Cpk(sys.argv[2])
        open(sys.argv[4], "wb").write(c.read(sys.argv[3]))
    elif cmd == "dat":
        items = dat(open(sys.argv[2], "rb").read())
        for nm, b in items:
            print(nm, len(b))
            if len(sys.argv) > 3:
                os.makedirs(sys.argv[3], exist_ok=True)
                open(os.path.join(sys.argv[3], nm), "wb").write(b)
