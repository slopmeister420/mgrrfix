"""static helpers over the mgrr exe (default image base 0x400000)."""
import struct, pefile, capstone
import os
EXE = os.environ.get("MGRR_EXE", os.path.join(os.path.dirname(os.path.abspath(__file__)), "../research/mgrr.exe"))
pe = pefile.PE(EXE, fast_load=True)
pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_IMPORT']])
BASE = pe.OPTIONAL_HEADER.ImageBase
data = open(EXE, 'rb').read()
text = next(s for s in pe.sections if s.Name.startswith(b'.text'))
TEXT_VA = BASE + text.VirtualAddress
TEXT = data[text.PointerToRawData:text.PointerToRawData + text.Misc_VirtualSize]
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
md.detail = True

def off(va):
    return pe.get_offset_from_rva(va - BASE)

def read(va, n):
    o = off(va); return data[o:o + n]

def u32(va): return struct.unpack('<I', read(va, 4))[0]
def f32(va): return struct.unpack('<f', read(va, 4))[0]

def imports():
    r = {}
    for e in pe.DIRECTORY_ENTRY_IMPORT:
        for i in e.imports:
            r[(i.name.decode() if i.name else '#%d' % i.ordinal)] = i.address
    return r

def find_all(pat, buf=TEXT, base=TEXT_VA):
    i = buf.find(pat); out = []
    while i >= 0:
        out.append(base + i); i = buf.find(pat, i + 1)
    return out

def refs32(target):
    """every 4-byte absolute reference to target inside .text"""
    return find_all(struct.pack('<I', target))

def dis(va, n=40):
    code = read(va, n * 8)
    for k, ins in enumerate(md.disasm(code, va)):
        print('%08x  %-24s %s %s' % (ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
        if k + 1 >= n: break

def str_va(s):
    i = data.find(s)
    return BASE + pe.get_rva_from_offset(i) if i >= 0 else None

def callers(target):
    """E8 rel32 calls and E9 jumps to target"""
    out = []
    import re
    for i in range(len(TEXT) - 5):
        b = TEXT[i]
        if b in (0xE8, 0xE9):
            if TEXT_VA + i + 5 + struct.unpack_from('<i', TEXT, i + 1)[0] == target:
                out.append(TEXT_VA + i)
    return out
