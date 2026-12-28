"""platinum .uid ui layout: root positions per file"""
import struct, sys, glob, os
def parse(d):
    n = struct.unpack_from('<I', d, 4)[0]
    off = struct.unpack_from('<I', d, 16)[0]
    ents = []
    for i in range(n):
        e = off + 432 * i
        f = struct.unpack_from('<108f', d, e); I = struct.unpack_from('<108i', d, e)
        ents.append(dict(pos=f[0:3], scale=f[6:9], parent=I[17], raw=I))
    return ents
def absolute(ents):
    out = []
    for i, e in enumerate(ents):
        x, y = e['pos'][0], e['pos'][1]; p = e['parent']; sx = sy = 1.0
        guard = 0
        while p >= 0 and guard < 64:
            pe = ents[p]; x = x * pe['scale'][0] + pe['pos'][0]; y = y * pe['scale'][1] + pe['pos'][1]; p = pe['parent']; guard += 1
        out.append((x, y))
    return out
if __name__ == '__main__':
    for fn in sorted(glob.glob(sys.argv[1] if len(sys.argv) > 1 else '*.uid')):
        d = open(fn, 'rb').read()
        try: ents = parse(d)
        except Exception as ex: print(fn, 'ERR', ex); continue
        ab = absolute(ents)
        roots = [(round(e['pos'][0]), round(e['pos'][1])) for e in ents if e['parent'] < 0]
        xs = [a[0] for a in ab]
        print('%s n=%d roots=%s x[%d..%d]' % (os.path.basename(fn), len(ents), roots[:6], min(xs), max(xs)))
