#!/usr/bin/env python3
"""Compares the pictures of two Linux builds of the game, scene by scene.

    cp build/port/host/dkr build/port/ref/dkr        # before a change
    python3 tests/port/regress.py [-j N] [scene...]  # after it, and after building again

The Linux build does the same thing every time, so a change that is only about speed must not change any pixel. Prints the
first picture that differs, for each screen, and leaves both versions in build/port/regress-*/.
"""
import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

from PIL import Image, ImageChops

ROOT = pathlib.Path(__file__).resolve().parents[2]
A, B, START, DOWN, RIGHT = 0x8000, 0x4000, 0x1000, '0:0:-70', '0:70:0'


def taps(*at):
    return ','.join(f'{t}-{t + 6}:{k:x}' if isinstance(k, int) else f'{t}-{t + 10}:{k}' for t, k in at)


ADVENTURE = taps((1300, START), *((t, A) for t in range(1500, 6000, 300)))
RACE = taps((1300, START), (1500, A), (1700, A), (2000, A), (2400, DOWN), *((t, A) for t in (2500, 2900, 3200, 3400, 3600)))
# name: (input, vertical blanks, a picture every N vertical blanks)
SCENES = {
    'demos': ('', 14000, 50),  # title sequence and its races, driven by the computer
    'adventure': (ADVENTURE + f',6300-6900:{A:x},6900-7300:{A:x}:70:0,7300-9000:{A:x}', 9000, 30),
    'race': (RACE + f',3800-9000:{A:x}', 7000, 20),
    'race-steer': (RACE + ',' + ','.join(f'{t}-{t + 60}:{A | (0x10 if t % 480 == 0 else 0x2000 if t % 360 == 0 else 0):x}:'
                                         f'{(-70, 0, 70, 0)[t // 120 % 4]}:0' for t in range(3800, 9000, 60)), 9000, 30),
}


def play(binary, scene, out):
    keys, frames, every = SCENES[scene]
    env = dict(os.environ, DKR_INPUT=keys, DKR_FRAMES=str(frames), DKR_SHOTS=str(every), DKR_SHOT_DIR=str(out))
    r = subprocess.run([binary], cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout.strip().split('\n')[-1]


def compare(scene, a, b):
    lines, ok = [], True
    names = sorted(p.name for p in a.glob('*.png'))
    if names != sorted(p.name for p in b.glob('*.png')):
        lines.append('different numbers of pictures')
        ok = False
    for screen, box in (('top', (0, 0, 256, 192)), ('bottom', (0, 192, 256, 384))):
        bad = []
        for n in names:
            if not (b / n).exists():
                break
            d = ImageChops.difference(Image.open(a / n).convert('RGB').crop(box), Image.open(b / n).convert('RGB').crop(box))
            if d.getbbox():
                bad.append((n, d.getbbox()))
        if bad:
            ok = False
            lines.append(f'{screen}: {len(bad)} of {len(names)} differ, first {bad[0][0]} in {bad[0][1]}')
        else:
            lines.append(f'{screen}: {len(names)} identical')
    return ok, f'{scene}: ' + '; '.join(lines)


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('scenes', nargs='*', help=', '.join(SCENES))
    p.add_argument('-j', type=int, default=2, help='games at the same time')
    p.add_argument('--ref', default='build/port/ref/dkr')
    p.add_argument('--new', default='build/port/host/dkr')
    args = p.parse_args()
    base = pathlib.Path(tempfile.mkdtemp(prefix='regress-', dir=ROOT / 'build/port'))
    jobs = []
    for scene in args.scenes or SCENES:
        for which, binary in (('ref', args.ref), ('new', args.new)):
            out = base / scene / which
            out.mkdir(parents=True)
            jobs.append((scene, which, ROOT / binary, out))
    with ThreadPoolExecutor(args.j) as pool:
        ends = list(pool.map(lambda j: play(j[2], j[0], j[3]), jobs))
    good = True
    for (scene, which, _, _), (code, last) in zip(jobs, ends):
        if code != 0:
            print(f'{scene} ({which}): exit code {code}: {last}')
            good = False
    for scene in args.scenes or SCENES:
        ok, text = compare(scene, base / scene / 'ref', base / scene / 'new')
        good &= ok
        print(text)
    print(base.relative_to(ROOT), 'OK' if good else 'DIFFERENT')
    return 0 if good else 1


if __name__ == '__main__':
    sys.exit(main())
