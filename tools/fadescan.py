"""finds per-frame accumulators in menu/ui code:  fld [r+N] ; fadd|fsub|fsubr [const] ; fst(p) [r+N]
(and fld [const] ; fadd [r+N] ; fstp [r+N]) with a small constant. prints rva, operand offset, value."""
import struct, sys
from pe import *
ranges=[tuple(int(x,16) for x in l.split()) for l in open(sys.argv[1])]
consts={}
out=[]
for st,en in ranges:
    ins=list(md.disasm(read(st,en-st),st))
    for i,x in enumerate(ins):
        if x.mnemonic not in ('fadd','fsub','fsubr','fld') or 'dword ptr [0x' not in x.op_str: continue
        a=int(x.op_str.split('[0x')[1].split(']')[0],16)
        if not (0x1600000<=a<0x1700000): continue
        try: v=f32(a)
        except Exception: continue
        if not (0.004<=v<=0.34): continue
        # neighbours
        prev=ins[i-1] if i else None; nxt=ins[i+1] if i+1<len(ins) else None
        def memreg(s):
            return s.split('dword ptr ')[1] if s and 'dword ptr [e' in s else None
        ok=False
        if x.mnemonic in ('fadd','fsub','fsubr') and prev and prev.mnemonic=='fld' and memreg(prev.op_str):
            for k in range(i+1,min(i+5,len(ins))):
                if ins[k].mnemonic in ('fst','fstp') and memreg(ins[k].op_str)==memreg(prev.op_str): ok=True;break
        if x.mnemonic=='fld' and nxt and nxt.mnemonic in ('fadd','fsubr','fsub') and memreg(nxt.op_str):
            for k in range(i+2,min(i+6,len(ins))):
                if ins[k].mnemonic in ('fst','fstp') and memreg(ins[k].op_str)==memreg(nxt.op_str): ok=True;break
        if ok:
            # operand offset: d9/d8 05/0d/25/2d abs32 -> modrm at +1, abs at +2
            b=x.bytes
            off=2 if b[1] in (0x05,0x0d,0x25,0x2d) else None
            if off is None: continue
            out.append((x.address,off,a,v,x.mnemonic))
for a,off,c,v,m in out: print('%x %d %x %.9g %s'%(a,off,c,v,m))
print(len(out),'sites', len(set(o[2] for o in out)),'constants',file=sys.stderr)
