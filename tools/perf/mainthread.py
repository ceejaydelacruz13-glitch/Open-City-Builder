#!/usr/bin/env python3
# Phase 6c T0, the main-thread list: reads an SC4_PERFLOG file and lists what held the main thread longer than a frame.
#   python3 -I scratch/s112/perf/mainthread.py PERFLOG [LIMIT_MS=16.7]
# Every "frame" line of the log carries the frame's interval and the milliseconds of each lap (tools+light+automata, sim,
# anim, jobs+audio, messages, pump, plot, gfx). Output: per lap, the number of frames in which it was the largest part of
# a frame over the limit, its total and worst time; then the 25 worst frames with the last note before each (the note
# says what the game was doing: a scenario step, a scroll, a simulator tick).
import collections, re, sys

path = sys.argv[1]
limit = float(sys.argv[2]) if len(sys.argv) > 2 else 16.7
frame = re.compile(r'^\s*([0-9.]+)\s+frame\s+([0-9.]+) ms(?: SLOW)? \|(.*?) draws (\d+)')
lap = re.compile(r' ([a-z0-9+]+) ([0-9.]+)')
by = collections.defaultdict(lambda: [0, 0.0, 0.0])
worst, note, frames, over = [], '', 0, 0
for line in open(path, errors='replace'):
    m = frame.match(line)
    if not m:
        note = line.strip()[:110]
        continue
    frames += 1
    laps = [(n, float(v)) for n, v in lap.findall(m.group(3))]
    interval = sum(v for _, v in laps)   # the frame's own work (the line's first number is the time since the frame before began)
    if interval <= limit or not laps:
        continue
    over += 1
    name, ms = max(laps, key=lambda p: p[1])
    e = by[name]
    e[0] += 1; e[1] += ms; e[2] = max(e[2], ms)
    worst.append((interval, float(m.group(1)), name, ms, int(m.group(4)), note))
print('%d frames, %d over %.1f ms' % (frames, over, limit))
print('%-22s %7s %10s %9s' % ('largest part', 'frames', 'total ms', 'worst ms'))
for name, (n, total, w) in sorted(by.items(), key=lambda p: -p[1][1]):
    print('%-22s %7d %10.0f %9.1f' % (name, n, total, w))
print()
for interval, at, name, ms, draws, last in sorted(worst, reverse=True)[:25]:
    print('%8.1f ms at %9.1f  %-20s %7.1f  draws %-6d after: %s' % (interval, at, name, ms, draws, last))
