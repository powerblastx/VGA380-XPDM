#!/usr/bin/env python3
"""Maintainer tool: writes vgapnp.vpatch with one BUILD entry per known driver build.
   make_vpatch.py out.vpatch  "name|orig.sys|final.sys" ...   (needs the ORIGINAL Microsoft files - never ship them)"""
import sys, hashlib
def sha(b): return hashlib.sha256(b).hexdigest()
L=["VGAPATCH sys 2","# VGAFix-XP7-efi v1.0 Beta - one BUILD per known vgapnp.sys build (x64)"]
for spec in sys.argv[2:]:
    name, op, fp = spec.split('|')
    o=open(op,'rb').read(); f=open(fp,'rb').read(); assert len(f)>=len(o)
    diffs=[i for i in range(len(o)) if o[i]!=f[i]]
    regs=[]
    for i in diffs:
        if regs and i-regs[-1][1]<=3 and i-regs[-1][0]<16: regs[-1][1]=i
        else: regs.append([i,i])
    assert len(regs)<=8, (name,len(regs))
    L+=["",f"BUILD {name}",f"SRC-SIZE {len(o)}",f"SRC-SHA256 {sha(o)}",f"DST-SIZE {len(f)}",f"DST-SHA256 {sha(f)}"]
    for a,b in regs: L.append(f"SET {a:X} {o[a:b+1].hex()} {f[a:b+1].hex()}")
    if len(f)>len(o): L.append("APPEND "+f[len(o):].hex())
    print(name,':',len(regs),'SET,',len(f)-len(o),'appended')
open(sys.argv[1],'w',newline='\n').write('\n'.join(L)+'\n')
