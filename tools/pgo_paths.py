#!/usr/bin/env python3
"""Make the console's profile (pgo-inplace/) usable in any checkout.

GCC finds a private (static, anonymous namespace) function's counts by a CRC-32 of its source file's path, its name and
its object's name. In a checkout with another path than the one that recorded the profile every such function is compiled
without its counts, silently (-Wno-missing-profile): all the hot copies (tools/localize_native.py), most of the renderer.
Measured on 2026-12-23 in one such checkout: 624 functions of draw.cpp, FastDrawLocked among them, and 1449 of the 2055
hot copies' shards besides.

  python tools/pgo_paths.py links <folder> <devkitPro>
      makes two links in <folder>, to this checkout and to devkitPro, whose paths have the CRC of the recording PC's.
      Configure and build through them, from inside the link (the shell's PWD must be the link's path, not ninja -C):
        export DEVKITPRO=<second link>; cmake -S <first link>/app -B <first link>/app/out/switch-pgo ...
        cd <first link>/app/out/switch-pgo && ninja
  python tools/pgo_paths.py shards <first link>
      writes app/config/hot_shards.txt, the shard each hot copy was recorded in, from the profile. After a new profile.
  python tools/pgo_paths.py check <a compile's output with -Wmissing-profile>
      counts the functions without a profile.
"""
import itertools
import os
import re
import subprocess
import sys

RECORDED_ROOT, RECORDED_DEVKITPRO = b'/Users/lolrd/work/gtav/port', b'/opt/devkitpro'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TABLE = []
for _i in range(256):
    _c = _i << 24
    for _ in range(8):
        _c = ((_c << 1) ^ 0x04C11DB7 if _c & 0x80000000 else _c << 1) & 0xFFFFFFFF
    TABLE.append(_c)
INVERSE = {t & 0xFF: i for i, t in enumerate(TABLE)}


def crc(state, data):
    for x in data:
        state = ((state << 8) & 0xFFFFFFFF) ^ TABLE[(state >> 24) ^ x]
    return state


def crc_back(state, data):
    for x in reversed(data):
        i = INVERSE[state & 0xFF]
        state = ((state ^ TABLE[i]) >> 8) | ((i ^ x) << 24)
    return state


def craft(prefix, want):
    """A path starting with prefix whose CRC is want (seven letters or digits more)."""
    letters = b'abcdefghijklmnopqrstuvwxyz0123456789'
    start = crc(0, prefix)
    ahead = {crc(start, a): bytes(a) for a in itertools.product(letters, repeat=4)}
    for b in itertools.product(letters, repeat=3):
        middle = ahead.get(crc_back(want, bytes(b)))
        if middle:
            return (prefix + middle + bytes(b)).decode()
    sys.exit('no such name; try another folder')


def links(folder, devkitpro):
    folder = os.path.abspath(folder)
    for name, target, recorded in (('gtavpgo-', ROOT, RECORDED_ROOT), ('dkppgo-', os.path.abspath(devkitpro), RECORDED_DEVKITPRO)):
        path = craft(os.path.join(folder, name).encode(), crc(0, recorded))
        if not os.path.islink(path):
            os.symlink(target, path)
        print(path, '->', target)


def shards(link):
    dump = os.path.join(os.environ.get('DEVKITPRO', '/opt/devkitpro'), 'devkitA64/bin/aarch64-none-elf-gcov-dump')
    profile, where = {}, {}
    k = 0
    while True:
        name = f'CMakeFiles/renut.dir/src/cpu/banjo_hot_shard_{k}.cpp'
        file = os.path.join(ROOT, 'pgo-inplace', name.replace('/', '#') + '.gcda')
        if not os.path.exists(file):
            break
        text = subprocess.run([dump, '-l', file], capture_output=True, text=True, check=True).stdout
        profile[k] = name.encode() + b'\0', {int(i) for i in re.findall(r'ident=(\d+)', text)}
        k += 1
    hot = os.path.join(ROOT, 'app/generated/hot')
    copies = [f[2:-2] for f in sorted(os.listdir(hot)) if f.startswith('n_') and f.endswith('.h')]
    for rid in copies:
        name = f'_ZN5banjo3hot{len("n_" + rid)}n_{rid}L{len("f_sub_" + rid)}f_sub_{rid}INS0_4FastEEEvR10PPCContextPhRT_'
        state = crc(crc(0, f'{link}/app/generated/hot/n_{rid}.h'.encode() + b'\0'), name.encode() + b'\0')
        for k, (aux, idents) in profile.items():
            if crc(state, aux) & 0x7FFFFFFF in idents:
                where[rid] = k
    print(f'{len(where)} of {len(copies)} copies found in {len(profile)} shards')
    if len(where) * 2 < len(copies):
        sys.exit('too few: is this the link made by "links"? hot_shards.txt not written')
    path = os.path.join(ROOT, 'app/config/hot_shards.txt')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write("# The shard each hot copy was in when pgo-inplace/ was recorded (tools/pgo_paths.py shards): a copy in another\n"
                "# shard loses its profile. tools/localize_native.py keeps to it; a copy not in it goes to the smallest shard.\n")
        f.writelines(f'{rid} {k}\n' for rid, k in sorted(where.items()))


def main():
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == 'links':
        links(a[1], a[2])
    elif len(a) == 2 and a[0] == 'shards':
        shards(a[1].rstrip('/'))
    elif len(a) == 2 and a[0] == 'check':
        print(open(a[1], errors='replace').read().count('not found in profile data'), 'functions without a profile')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
