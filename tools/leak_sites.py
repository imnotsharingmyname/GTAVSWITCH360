"""Names the callers in the leak finder's log lines (app/src/gtav/gtav_leak_finder.cpp).
  python tools/leak_sites.py gtav.log app/out/switch-leaks/renut.elf [addr2line]
Prints the last report of the last session: who holds the heap, and who grew since the session settled."""
import re, subprocess, sys

log, elf = sys.argv[1:3]
a2l = sys.argv[3] if len(sys.argv) > 3 else 'aarch64-none-elf-addr2line'
reports = []
for line in open(log, errors='replace'):
    if '[leaks]' not in line:
        continue
    text = line.split('[leaks] ', 1)[1].strip()
    if text.startswith('about'):
        reports.append([line[1:20] + ' ' + text])
    elif reports:
        reports[-1].append(text)
if not reports:
    sys.exit('no [leaks] lines in ' + log)
last = reports[-1]
offsets = sorted({a for t in last[1:] for a in t.rsplit(':', 1)[1].split()})
# a return address: the call is the instruction before it
out = subprocess.run([a2l, '-e', elf, '-f', '-C', '-s'] + [hex(int(a, 16) - 4) for a in offsets],
                     capture_output=True, text=True, check=True).stdout.splitlines()
name = {a: re.sub(r'\(.*', '', out[2 * i])[:90] + ' ' + out[2 * i + 1] for i, a in enumerate(offsets)}
print(last[0])
for t in last[1:]:
    head, at = t.rsplit(':', 1)
    print(head)
    for a in at.split():
        print('     ', name[a])
