#!/usr/bin/env python3
# Phase 6h: the tuning statics' defaults. Every Windows (GOG 1.1.641) property read straight into a static
# (GetPropertyValue(holder, prop, &DAT_00xxxxxx)) whose initial value in the exe is not zero, with the port lines that use the
# same property id: a port default that differs matters whenever an exemplar (or a mod) lacks the property.
#   python3 -I tools/names/staticscan.py > out.tsv      (columns: windows function, property, static, as int, as float, port hits)
# Inputs (local, never committed): scratch/win-named/functions/*.c, scratch/testbed/game/Apps/SimCity 4.exe.
# s111: found zero defaults in landfill, terrain, construction, demolition, audio, budget and terrain view.
import os, re, struct, glob
d=open('scratch/testbed/game/Apps/SimCity 4.exe','rb').read()
pe=struct.unpack_from('<I',d,0x3c)[0]; n=struct.unpack_from('<H',d,pe+6)[0]; opt=struct.unpack_from('<H',d,pe+20)[0]
base=struct.unpack_from('<I',d,pe+24+28)[0]; sec=pe+24+opt
secs=[struct.unpack_from('<8sIIII',d,sec+40*i) for i in range(n)]
def raw(va,size=4):
    rva=va-base
    for name,vs,va_,rs,rp in secs:
        if va_<=rva<va_+vs:
            off=rva-va_
            return d[rp+off:rp+off+size] if off+size<=rs else b'\0'*size
    return None
port={}
for f in glob.glob('native/src/**/*.cpp', recursive=True)+glob.glob('native/src/**/*.h', recursive=True):
    for i,l in enumerate(open(f, errors='replace')):
        for m in re.finditer(r'0x([0-9a-fA-F]{8})', l):
            port.setdefault(m.group(1).lower(), []).append(f'{f[len("native/src/"):]}:{i+1}')
pat=re.compile(r'\(\s*[\w*()]+\s*,\s*0x([0-9a-f]{6,8})\s*,\s*\(?[\w *]*\)?&?_?DAT_00([0-9a-f]{6})\s*\)')
rows=[]
for f in sorted(glob.glob('scratch/win-named/functions/*.c')):
    t=open(f, errors='replace').read()
    head=t.split('\n',1)[0]
    name=re.search(r'/\* (\S+) @',head); name=name.group(1) if name else os.path.basename(f)
    for m in pat.finditer(t):
        prop=m.group(1).rjust(8,'0'); a=int(m.group(2),16); b=raw(a)
        if not b or b==b'\0\0\0\0': continue
        i=struct.unpack('<i',b)[0]; fl=struct.unpack('<f',b)[0]
        hits=port.get(prop,[])
        rows.append((name,prop,hex(a),i,fl,' '.join(hits[:3])))
for r in rows: print('\t'.join(map(str,r)))
