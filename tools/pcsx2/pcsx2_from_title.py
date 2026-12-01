"""Boot Shinobido in PCSX2, wait for the title screen (its logo lit, steady), then press a script timed from there.

PCSX2's boot takes a different time each run (hundreds of frames), so a script's frames from launch miss the title's
menu; here they count from the moment the title is seen. The pad is the hidden virtual DualShock 4 (vpad.py), the
window captured with PrintWindow (pcsx2_vpad_replay.py): no focus taken.
  python tools/pcsx2/pcsx2_from_title.py SCRIPT OUTDIR [--seconds S] [--every E]
SCRIPT: `frame:BUTTON/held` as the port's pad scripts, frames (1/25 s) after the title is seen.
Captures every E seconds (default 0.5) for S seconds (default 60) after the title, named by their frame from it.
"""
import argparse, os, shutil, subprocess, sys, threading, time
sys.path.insert(0, os.path.dirname(__file__))
from vpad import VirtualPad
from pad_script_to_p2m2 import parse
import ctypes
from ctypes import wintypes
from pcsx2_vpad_replay import PCSX2, ISO, capture

from PIL import Image

FRAME = 0.04
user32 = ctypes.windll.user32


def window_of(pid):
    """PCSX2's largest visible titled window (it has several: its main window, the game's while it runs)."""
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(h, _):
        p = wintypes.DWORD(); user32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user32.IsWindowVisible(h) and user32.GetWindowTextLengthW(h) > 0:
            if user32.IsIconic(h):  # minimized (e.g. the desktop shown): nothing to capture; restored, not focused
                user32.ShowWindow(h, 4)  # SW_SHOWNOACTIVATE
            r = wintypes.RECT(); user32.GetClientRect(h, ctypes.byref(r))
            found.append((r.right * r.bottom, h))
        return True
    user32.EnumWindows(cb, 0)
    found = [f for f in found if f[0] > 0]
    return max(found)[1] if found else None


def title_shown(path):
    """The title's menu up: the logo's grey-white letters (above 100) across the upper middle of the 4:3 picture, the
    backdrop below its sides dark (the river opening's bright sky has the letters' share but not the dark sides)."""
    im = Image.open(path).convert('L')
    w, h = im.size
    y0 = 21  # PCSX2's menu bar above the picture, its status bar below
    ph = h - y0 - 26
    pw = ph * 4 // 3
    x0 = (w - pw) // 2
    p = im.crop((x0, y0, x0 + pw, y0 + ph))
    hist = p.crop((int(pw * 0.30), int(ph * 0.10), int(pw * 0.70), int(ph * 0.32))).histogram()
    letters = sum(hist[100:]) / max(1, sum(hist))
    def mean(r):
        hh = r.histogram()
        return sum(i * c for i, c in enumerate(hh)) / max(1, sum(hh))
    sides = max(mean(p.crop((0, ph // 2, pw // 4, ph))), mean(p.crop((pw * 3 // 4, ph // 2, pw, ph))))
    # the copyright's grey lines at the bottom, shown with the menu (the menu takes the pad from then on; the intro's
    # logo, on black or on a red splash, has none)
    bottom = p.crop((int(pw * 0.2), int(ph * 0.86), int(pw * 0.8), int(ph * 0.97))).histogram()
    lines = sum(bottom[90:]) / max(1, sum(bottom))
    # the menu's item in red under the logo (New Game, Game Data...): shown once the menu takes the pad; a movie's
    # shots have no such red there
    rgb = Image.open(path).convert('RGB').crop((x0, y0, x0 + pw, y0 + ph)).crop(
        (int(pw * 0.35), int(ph * 0.70), int(pw * 0.65), int(ph * 0.82)))
    red = sum(1 for r, g, b in rgb.getdata() if r > 110 and r > g + 60 and r > b + 60) / max(1, rgb.size[0] * rgb.size[1])
    return 0.08 < letters < 0.5 and 8 < sides < 35 and 0.03 < lines < 0.25 and red > 0.01


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('script'); ap.add_argument('outdir')
    ap.add_argument('--seconds', type=float, default=60.0)
    ap.add_argument('--every', type=float, default=0.5)
    ap.add_argument('--boot-limit', type=float, default=180.0)
    ap.add_argument('--keep-looks', action='store_true', help='keep the looks for the title (OUTDIR/looks)')
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    presses = sorted((start * FRAME, duration * FRAME, name) for start, duration, name in parse(
        open(a.script, encoding='utf-8').read(), extra={'TOUCHPAD'}))  # TOUCHPAD: with_audio_capture.sh's toggle
    probe = os.path.join(a.outdir, '_probe.png')
    with VirtualPad() as pad:
        time.sleep(1)
        proc = subprocess.Popen([PCSX2, '-fastboot', '--', ISO])
        launched = time.perf_counter()
        h, seen = None, 0
        try:
            # the title's menu, seen on two looks in a row
            while time.perf_counter() - launched < a.boot_limit:
                time.sleep(0.5)
                h = h or window_of(proc.pid)
                ok = bool(h) and capture(h, probe)
                if not ok:  # the window gone or another (PCSX2 makes its game window as the game starts): look again
                    if a.keep_looks:
                        print(f'{time.perf_counter() - launched:.1f} s: no capture (window {h})', file=sys.stderr)
                    h = None
                    if os.path.exists(probe):
                        os.remove(probe)
                if ok and a.keep_looks:
                    os.makedirs(os.path.join(a.outdir, 'looks'), exist_ok=True)
                    shutil.copy(probe, os.path.join(a.outdir, 'looks', f'{time.perf_counter() - launched:06.1f}.png'))
                if ok and title_shown(probe):
                    seen += 1
                    if seen >= 2:
                        break
                else:
                    seen = 0
            else:
                print('no title seen', file=sys.stderr)
                return 1
            print(f'title at {time.perf_counter() - launched:.1f} s after launch')
            t0 = time.perf_counter()
            # The pad on a thread of its own: a capture can block for seconds (PrintWindow), and a press due then
            # would be pressed and released at once (missed) or released late (held: the menu's cursor repeats).
            # A press is released its duration after it went down; a late one delays the rest of the script by as
            # much (presses due together after a stall would otherwise go down at once).
            stop = threading.Event()

            def drive():
                held, at, late = {}, 0, 0.0
                while not stop.is_set():
                    now = time.perf_counter() - t0
                    changed = False
                    for name, until in list(held.items()):
                        if until <= now:
                            del held[name]
                            changed = True
                    if at < len(presses) and presses[at][0] + late <= now:
                        start, duration, name = presses[at]
                        if now - start - late > 0.1:
                            print(f'{name} at {start / FRAME:.0f} pressed {(now - start - late) / FRAME:.0f} frames late;'
                                  f' the rest of the script delayed as much', file=sys.stderr)
                            late = now - start
                        held[name] = now + duration
                        changed = True
                        at += 1
                    if changed:
                        pad.set(set(held))
                    time.sleep(0.002)

            driver = threading.Thread(target=drive, daemon=True)
            driver.start()
            nxt = 0.0
            try:
                while (now := time.perf_counter() - t0) < a.seconds:
                    if now >= nxt:
                        capture(h, os.path.join(a.outdir, f'pcsx2_{int(now / FRAME):06d}.png'))
                        nxt = max(nxt + a.every, time.perf_counter() - t0)  # after a stall: on, not catching up
                    time.sleep(0.005)
            finally:
                stop.set()
                driver.join()
        finally:
            proc.kill()
            if os.path.exists(probe):
                os.remove(probe)
    print('done', a.outdir)
    return 0


if __name__ == '__main__':
    sys.exit(main())
