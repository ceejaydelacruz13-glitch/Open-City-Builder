#!/usr/bin/env python3
# tools/identity/trafficrecord.py A.sc4 [B.sc4]
# Decodes the traffic simulator's record (class 0x6990c1aa, version 40 or 41, save-records.md 7.1.1) of a saved city field by
# field. With one file: prints the fields. With two: prints every field that differs and ends with "N fields differ" (exit 1) or
# "same" (exit 0). Object references are compared by null / class id only (a save numbers its objects afresh); the transit
# switches without their ids and buildings, and hash-ordered tables (edge densities, damage cell sets, tunnels) as sets. The part
# after the free destinations (the neighbour pools' property records, the per-type counts, the ferry terminals) is compared as bytes.
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from savediff import load  # noqa: E402

TRAFFIC = 0x6990c1aa


class Reader:
    def __init__(self, data):
        self.d, self.at = data, 0

    def take(self, fmt):
        v = struct.unpack_from('<' + fmt, self.d, self.at)
        self.at += struct.calcsize('<' + fmt)
        return v if len(v) > 1 else v[0]

    def ref(self):
        oid = self.take('I')
        return ('ref', self.take('I')) if oid else ('null',)


def decode(data):
    r = Reader(data)
    f = {}
    v = f['version'] = r.take('H')
    if v < 40:
        sys.exit('record version %d: only 40 and 41 are decoded' % v)
    A, B, C, D = r.take('iiii')
    f['counts'] = (A, B, C, D)
    f['grids'] = tuple(r.ref() for _ in range(6))
    rows, cols = r.take('II')
    f['destination map'] = (rows, cols, r.d[r.at:r.at + rows * cols])
    r.at += rows * cols
    n = r.take('I')
    f['volume grids'] = tuple(r.ref() for _ in range(n))
    f['0x69d5c3fa grid'] = r.ref()
    f['peak ratio grid'] = r.ref()
    dens = {}
    for _ in range(r.take('I')):
        k = r.take('I')
        dens[k] = r.take('33H')
    f['edge densities'] = dens
    f['jobs (capacity, attempted, routed)'] = tuple(r.take('III') for _ in range(3))
    f['switch grids'] = (r.ref(), r.ref())
    r.take('I')                                                   # the next switch id: numbered afresh
    sw = []
    for _ in range(r.take('I')):
        r.take('I')
        r.ref()
        load, tf, cap = r.take('fff')
        acc = r.take('BBB')
        c1, c2 = r.take('ff')
        rules = tuple(r.take('BBBBBHH') for _ in range(r.take('I')))
        toll, inter = r.take('fB')
        sw.append((load, tf, cap, acc, c1, c2, rules, toll, inter))
    f['transit switches'] = sorted(sw, key=repr)
    f['departments'] = (r.ref(), r.ref())
    total, transit = r.take('qf')
    toll = r.take('f') if v >= 41 else 0.0
    last, acc = r.take('fd')
    fees = r.take('d') if v >= 41 else 0.0
    f['income (total, transit, toll, last month, acc, fees)'] = (total, transit, toll, last, acc, fees)
    f['cycle start date'] = r.take('I')
    f['strike (state, months)'] = r.take('Bi')
    for net in ('road', 'rail'):
        cells, damaged, rate = r.take('IIf')
        intact = frozenset(r.take('H') for _ in range(r.take('I')))
        broken = frozenset(r.take('H') for _ in range(r.take('I')))
        f['%s damage (cells, damaged, rate)' % net] = (cells, damaged, rate)
        f['%s damage cell sets' % net] = (intact, broken)
    f['cycle state'] = r.take('B')
    f['scanning iterator'] = r.take('biiIiiii')
    f['intersection dirty (flag, rect)'] = r.take('Biiii')
    f['network changed'] = r.take('B')
    f['strategy bucket (counter, bucket)'] = r.take('II')
    f['phase position'] = r.take('hh')
    f['lot iterator'] = r.take('bbiiiiiii')
    f['continue search'] = r.take('B')
    f['search context'] = (r.take('Bf'), r.take('ii'), r.take('I'), r.take('4I'), r.take('B'), r.take('I'), r.take('4i'),
                           r.take('%dI' % (3 * D)), r.take('BB'))
    f['pacing (processed, day, total, days)'] = r.take('iiiI')
    f['unused words'] = r.take('III')
    f['pass (total, reroute, search)'] = r.take('iii')
    f['pass counters'] = r.take('10I')
    for name in ('published', 'working'):
        rows = tuple(r.take('fIiif') for _ in range(A + B))
        recs = r.take('%dH' % (A + B))
        pot = r.take('H')
        e = r.take('i')
        srows = tuple(r.take('Hfiif') for _ in range(e))
        tail = r.take('ffBfB')
        f['%s statistics rows' % name] = rows
        f['%s records per type' % name] = recs
        f['%s pothole count' % name] = pot
        f['%s switch statistics' % name] = srows
        f['%s tail' % name] = tail
    tunnels = {}
    for _ in range(r.take('I')):
        k = r.take('H')
        tunnels[k] = (r.take('BBHH'), r.take('%df' % D))
    f['tunnels'] = tunnels
    f['commute (avg car, car sum, count, freight sum, count)'] = r.take('ffIfI')
    f['cells per network type'] = r.take('%dI' % A)
    f['free destinations'] = tuple(r.take('I') for _ in range(r.take('I')))
    f['pools, type counts, ferries (bytes)'] = r.d[r.at:]
    return f


def short(v):
    s = repr(v)
    return s if len(s) < 160 else s[:150] + '... (%d chars)' % len(s)


def record(path):
    recs = [d for (t, g, i), d in load(path).items() if t == TRAFFIC]
    if len(recs) != 1:
        sys.exit('%s: %d traffic records' % (path, len(recs)))
    data = recs[0]
    if len(data) >= 12 and struct.unpack_from('<I', data, 0)[0] == len(data):   # the class store's header: size, CRC, object id
        data = data[12:]
    return decode(data)



def main():
    a = record(sys.argv[1])
    if len(sys.argv) < 3:
        for k, v in a.items():
            print('%s: %s' % (k, short(v)))
        sys.exit(0)
    b = record(sys.argv[2])
    bad = 0
    for k in a:
        if a[k] != b[k]:
            bad += 1
            if isinstance(a[k], dict):
                ka, kb = set(a[k]), set(b[k])
                diff = sum(1 for x in ka & kb if a[k][x] != b[k][x])
                print('differs: %s: %d / %d entries, %d only in A, %d only in B, %d changed' % (k, len(ka), len(kb), len(ka - kb), len(kb - ka), diff))
            else:
                print('differs: %s\n   A %s\n   B %s' % (k, short(a[k]), short(b[k])))
    print('same' if bad == 0 else '%d fields differ' % bad)
    sys.exit(0 if bad == 0 else 1)


if __name__ == '__main__':
    main()
