"""One console session of gtav.log and rex_profile.log in a page: frame rate, 1 % low, CPU and GPU time, memory growth, clocks.
usage: session_report.py LOGS_FOLDER (the card's switch/gtav-nx/logs, or a copy with gtav.log and rex/)"""
import os
import re
import sys

folder = sys.argv[1]
lines = open(os.path.join(folder, 'gtav.log'), errors='replace').read().splitlines()
starts = [i for i, l in enumerate(lines) if 'Loaded config' in l]
lines = lines[starts[-1]:] if starts else lines


def seconds(line):
    m = re.search(r'(\d\d):(\d\d):(\d\d)\.', line[:40])
    return int(m[1]) * 3600 + int(m[2]) * 60 + int(m[3]) if m else None


pace = []
for l in lines:
    m = re.search(r'frame pacing.*?: (\d+) game frames, mean ([\d.]+) ms.*?1 % low ([\d.]+).*?render thread busy: mean ([\d.]+)'
                  r'.*?GPU: mean ([\d.]+)', l)
    if m and float(m[2]) > 15:  # menus and loading left out
        pace.append([float(x) for x in m.groups()])
idle = [p for p in pace if p[3] < 5]  # a pause screen or an empty view: next to no drawing, and it lifts the mean
if len(idle) < len(pace):
    pace = [p for p in pace if p[3] >= 5]
    print(f'{len(idle)} idle windows left out (render thread under 5 ms)')
if pace:
    n = sum(p[0] for p in pace)
    mean = lambda k: sum(p[0] * p[k] for p in pace) / n
    lows = sorted(p[2] for p in pace)
    print(f'{len(pace)} windows of play: {1000 / mean(1):.1f} real fps, median 1 % low {lows[len(lows) // 2]:.1f}, worst {lows[0]:.1f}; '
          f'render thread {mean(3):.1f} ms, GPU {mean(4):.1f} ms a frame')
shown = [(float(m[1]), float(m[2])) for l in lines if (m := re.search(r'\[lsfg\].*?: ([\d.]+) real fps, ([\d.]+) shown', l))]
if shown:
    k = len(shown)
    print(f'frame generation: {sum(s[0] for s in shown) / k:.1f} real, {sum(s[1] for s in shown) / k:.1f} shown a second')

heap, lent = [], 0  # the heap taken plus the GPU region's memory lent to the CPU side: the loan alone hides a leak
for l in lines:
    if m := re.search(r'(\d+) MB in \d+ ranges lent to the CPU', l):
        lent = int(m[1])
    m = re.search(r'Memory: heap (\d+) MB taken from it so far', l) or re.search(r'\((\d+) MB taken from it so far', l)
    if m and seconds(l) is not None:
        heap.append((seconds(l) / 60, int(m[1]) + lent))
if len(heap) > 2:
    late = [h for h in heap if h[0] >= heap[0][0] + (heap[-1][0] - heap[0][0]) / 3]  # without the first third: loading
    ax = sum(h[0] for h in late) / len(late)
    ay = sum(h[1] for h in late) / len(late)
    slope = sum((h[0] - ax) * (h[1] - ay) for h in late) / max(1e-9, sum((h[0] - ax) ** 2 for h in late))
    print(f'heap and loan: {heap[0][1]} -> {heap[-1][1]} MB in {heap[-1][0] - heap[0][0]:.1f} min; {slope:+.1f} MB a minute after the first third')
else:
    print('heap: no memory lines found')

cost, clocks = [], set()
path = os.path.join(folder, 'rex', 'rex_profile.log')
if os.path.exists(path):
    for block in re.split(r'\n(?===== )', open(path, errors='replace').read()):
        m = re.match(r'==== [\d.]+ s \| mode: \w+ \| game ([\d.]+) fps \| CPU total (\d+)%', block)
        if m and float(m[2]) > 200 and float(m[1]) > 0:
            cost.append(float(m[2]) * 10 / float(m[1]))
        c = re.search(r'clocks: (CPU [\d.]+ MHz, GPU [\d.]+ MHz, memory [\d.]+ MHz)', block)
        if c and m:
            clocks.add(c[1])
if cost:
    print(f'CPU, all cores: {sum(cost) / len(cost):.0f} ms a frame, lowest window {min(cost):.0f} (60 fps leaves 66.7 on four cores)')
print('clocks seen:', '; '.join(sorted(clocks)) or 'none')

for l in lines:  # gtav_high_fps.cpp: the comparison inside the session, and Auto's changes
    if '[bench]' in l and 'starts' not in l:
        print(l[l.index('[bench]'):])
auto = [l for l in lines if '[auto fps]' in l]
if auto:
    print(f'Auto changed the frame rate {len(auto)} times')

# Comparable between sessions whatever was on the screen: by draws a frame, idle windows left out.
work = []
for l in lines:
    m = re.search(r'\] 10\.\d s: (\d+) game frames \(([\d.]+) fps\), render thread busy ([\d.]+) ms a frame .*?GPU ([\d.]+) ms a frame.*?; (\d+) draws', l)
    if m and int(m[1]) and float(m[3]) >= 5:
        work.append((int(m[5]) / int(m[1]), float(m[2]), float(m[3]), float(m[4])))
for low, high in ((0, 1800), (1800, 2600), (2600, 1 << 30)):
    w = [x for x in work if low <= x[0] < high]
    if w:
        k = len(w)
        print(f'{low}-{high if high < 1 << 30 else "..."} draws a frame, {k} windows: {sum(x[1] for x in w) / k:.1f} fps, GPU {sum(x[3] for x in w) / k:.1f} ms, '
              f'render thread {1000 * sum(x[2] for x in w) / sum(x[0] for x in w):.2f} ms per 1000 draws')
for l in lines:
    if '[minute]' in l or '[frame generation]' in l:
        print(l[l.index('['):][-230:])
