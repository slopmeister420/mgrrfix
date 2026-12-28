import struct
from pe import *
def vtables(cls):
    s=b'.?AV'+cls.encode()+b'@@\0'
    i=data.find(s)
    if i<0: return []
    td=BASE+pe.get_rva_from_offset(i)-8
    out=[]
    for col in [r for r in find_all(struct.pack('<I',td), data, BASE) ]:
        pass
    # search COLs in .rdata: sig 0, off, cdoff, td, chd
    rd=next(s for s in pe.sections if s.Name.startswith(b'.rdata'))
    buf=data[rd.PointerToRawData:rd.PointerToRawData+rd.SizeOfRawData]
    for a in find_all(struct.pack('<I',td),buf,BASE+rd.VirtualAddress):
        col=a-12
        if u32(col)!=0: continue
        for v in find_all(struct.pack('<I',col),buf,BASE+rd.VirtualAddress):
            out.append((v+4,u32(col+4)))
    return out
def slots(vt,n=40):
    r=[]
    for i in range(n):
        v=u32(vt+4*i)
        if not (TEXT_VA<=v<TEXT_VA+len(TEXT)): break
        r.append(v)
    return r
