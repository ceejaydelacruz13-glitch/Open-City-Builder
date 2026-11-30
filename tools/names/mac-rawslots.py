#!/usr/bin/env python3
# Fills the vtable slots tools/names/mac-tables.sh left as "?" (no Ghidra data reference at the slot) from the Mac
# reference binary itself: the slot's dword is read through the Mach-O segment map, and a value that is the start of a
# function in re/names/mac/funcs.tsv names the slot. Rewrites re/names/mac/vtables.tsv in place; other slots unchanged.
#   python3 -I tools/names/mac-rawslots.py [<Mac i386 binary>, default scratch/downloads/mac-reva/SC4RH-i386]
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'scratch', 'downloads', 'mac-reva', 'SC4RH-i386')
O = os.path.join(ROOT, 're', 'names', 'mac')

data = open(BIN, 'rb').read()
magic, cputype, _, _, ncmds, _, _ = struct.unpack_from('<7I', data, 0)
if magic != 0xfeedface or cputype != 7:
    sys.exit('not a Mach-O i386 executable: %s' % BIN)
segs = []  # (vmaddr, vmsize, fileoff, filesize)
off = 28
for _ in range(ncmds):
    cmd, size = struct.unpack_from('<2I', data, off)
    if cmd == 1:  # LC_SEGMENT
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<4I', data, off + 24)
        segs.append((vmaddr, vmsize, fileoff, filesize))
    off += size


def dword(va):
    for vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= va < vmaddr + filesize:
            return struct.unpack_from('<I', data, fileoff + va - vmaddr)[0]
    return None


fname = {}
for line in open(os.path.join(O, 'funcs.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        fname[int(c[0], 16)] = c[2]

path = os.path.join(O, 'vtables.tsv')
out, filled, left = [], 0, 0
for line in open(path, encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 7 and c[6] == '?':
        v = dword(int(c[4], 16))
        if v in fname:
            c[5], c[6] = '%08x' % v, fname[v]
            filled += 1
        else:
            left += 1
    out.append('\t'.join(c))
open(path, 'w', encoding='utf-8').write('\n'.join(out) + '\n')
print('mac raw slots: %d filled from the binary, %d still unknown' % (filled, left))
