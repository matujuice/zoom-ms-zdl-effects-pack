#!/usr/bin/env python3
"""A/B test of the ZDL handlers (Dll entry, on/off, knob edit) on emulated stock firmware.

    py tools/emu_handler_test.py [EFFECT ...] [--old REF] [--emu EXE] [--fw DIR] [--out DIR]

Runs the full stock MS-70CDR 2.10 firmware in the c6xboot emulator twice per
effect: once with the ZDL from git REF (default origin/main) and once with the
ZDL in dist/. The effect replaces DELAY.ZDL, the first DLY entry in
FLST_SEQ.ZDT, in the flash file system (pack effects are type 8 = DLY; in
another category's list the firmware ends that list at it). The event script
holds the effect-type button for SELECT CATEGORY, picks DLY (cursor, then the
footswitch confirms), presses knob 3 to open the parameter screen, toggles the
footswitch off and on there, turns every knob on every page and snaps the LCD.

Pass: no halt or ERROR, the effect's screen is shown, every knob turn changes
the screen, and old vs new give the same screens (below the page-tab strip,
whose blink phase is timing-dependent) and nearly the same audio. Each knob
turns 8 clicks away from the end of its range it starts at.

Emulator: --emu or ZOOM_EMU (default $TEMP/emu/build/c6xboot.exe). Firmware:
--fw or ZOOM_FW (default $TEMP/fwc/stock), a folder with the four stock parts
129_main_OS.bin, 133_data_133.bin, 136_bootloader.bin, 137_file_system.bin.
If either is missing the test prints SKIP and exits 0. One run takes about
6-8 minutes; runs go in parallel (JOBS, default 6).
"""
from __future__ import annotations

import argparse
import math
import os
import struct
import subprocess
import sys
import wave
from array import array
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TEMP = Path(os.environ.get("TEMP", "/tmp"))
PARTS = ("129_main_OS.bin", "133_data_133.bin", "136_bootloader.bin", "137_file_system.bin")
TARGET = "DELAY.ZDL"
KNOB = {1: (17, 30), 2: (18, 29), 3: (26, 28)}   # encoder pins
UP = {1: 8, 2: 8, 3: -8}                            # 8 clicks up; knob 3 counts the other way
HEADER = 40                                      # snap rows of the name/page-tab strip (tab blink is timing-dependent)
NEXT_FX, CURSOR, FOOTSW, PAGE = 7, 4, 35, 27      # effect-type "next", cursor, footswitch, knob 3 press
T0, STEP = 6500, 600                             # Play screen is up by ~6 s with -flashfast

# ---- flash file system (format: zoom-ms-modding zoomms/updater.py) ----
BLOCK, HDR, PAYLOAD, END = 4096, 6, 4090, 0xFFFF
TABLES, DATA0 = (3, 5, 7, 9), 10


def replace_file(img: bytes, name: str, content: bytes) -> bytes:
    """Return the file system image with file `name` holding `content`."""
    out = bytearray(img)
    nblocks = len(img) // BLOCK - DATA0
    live = [t for t in TABLES if img[t * BLOCK + 1] == 0xA5 and img[t * BLOCK + 5] == 0xFF and img[t * BLOCK + 4] == 0xFF]
    tb = live[0] * BLOCK
    chains, entry_pos = {}, None
    for pos in range(tb + 8, tb + 2 * BLOCK, 32):
        raw = img[pos:pos + 32]
        if raw[:8] == b"\xff" * 8:
            continue
        fname = raw[8:20].split(b"\0", 1)[0].decode("latin-1")
        blk, chain = struct.unpack_from("<H", raw)[0], []
        while blk != END:
            chain.append(blk)
            blk = struct.unpack_from("<H", img, (DATA0 + blk) * BLOCK + 2)[0]
        chains[fname] = chain
        if fname == name:
            entry_pos = pos
    if entry_pos is None:
        raise KeyError(name)
    used = {b for f, c in chains.items() if f != name for b in c} | {0}
    free = sorted(set(chains[name]) | (set(range(nblocks)) - used))
    need = max(1, math.ceil(len(content) / PAYLOAD))
    if need > len(free):
        raise ValueError(f"{name}: needs {need} blocks, {len(free)} free")
    blocks = free[:need]
    for b in chains[name]:
        out[(DATA0 + b) * BLOCK:(DATA0 + b + 1) * BLOCK] = b"\xff" * BLOCK
    for i, b in enumerate(blocks):
        chunk = content[i * PAYLOAD:(i + 1) * PAYLOAD]
        off = (DATA0 + b) * BLOCK
        prev = blocks[i - 1] if i else END
        nxt = blocks[i + 1] if i + 1 < need else END
        out[off:off + BLOCK] = struct.pack("<HHH", prev, nxt, len(chunk)) + chunk + b"\xff" * (PAYLOAD - len(chunk))
    struct.pack_into("<H", out, entry_pos, blocks[0])
    struct.pack_into("<I", out, entry_pos + 4, len(content))
    return bytes(out)


def read_file(img: bytes, name: str) -> bytes:
    """Read a file back (used by the self-check)."""
    tb = next(t for t in TABLES if img[t * BLOCK + 1] == 0xA5 and img[t * BLOCK + 4] == 0xFF and img[t * BLOCK + 5] == 0xFF) * BLOCK
    for pos in range(tb + 8, tb + 2 * BLOCK, 32):
        raw = img[pos:pos + 32]
        if raw[8:20].split(b"\0", 1)[0].decode("latin-1") == name:
            blk, size, data = struct.unpack_from("<H", raw)[0], struct.unpack_from("<I", raw, 4)[0], b""
            while blk != END:
                off = (DATA0 + blk) * BLOCK
                _, blk, n = struct.unpack_from("<HHH", img, off)
                data += img[off + HDR:off + HDR + n]
            assert len(data) == size, (name, len(data), size)
            return data
    raise KeyError(name)


# ---- one emulator run ----

def knob_dirs(zdl: Path) -> list[int]:
    """Per knob +1 (turn up) or -1 (turn down): away from the end of the range it starts at."""
    r = subprocess.run([sys.executable, "-B", str(ROOT / "build" / "dump_zdl_descriptor.py"), str(zdl)],
                       capture_output=True, text=True, check=True)
    rows = [l.split() for l in r.stdout.splitlines() if l.split()[1:2] == ["param"]]
    return [-1 if int(f[4]) >= int(f[3]) else 1 for f in rows]   # f[3] = max, f[4] = default


def events(dirs: list[int]) -> tuple[list[str], list[tuple[str, int]]]:
    """Emulator args and [(label, ms)] for each LCD snap; audio is measured between snaps."""
    a, snaps, t, knobs = [], [], T0, len(dirs)

    def snap(label):
        nonlocal t
        snaps.append((label, t + STEP - 100))
        a.extend(["-snap", f"{t + STEP - 100}:s{len(snaps) - 1:02d}.png"])
        t += STEP

    snap("boot")
    a += ["-press", f"{t}:{NEXT_FX}:2500"]; t += 2000; snap("category")   # long press
    a += ["-press", f"{t}:{CURSOR}:120"]; snap("DLY")
    a += ["-press", f"{t}:{FOOTSW}:120"]; snap("effect")
    # knob 3 press opens the parameter screen; a turn there would lose a timing-dependent number of clicks
    a += ["-press", f"{t}:{PAGE}:120"]; snap("params")
    a += ["-press", f"{t}:{FOOTSW}:120"]; snap("off")
    a += ["-press", f"{t}:{FOOTSW}:120"]; snap("on")
    for page in range((knobs + 2) // 3):
        if page:
            a += ["-press", f"{t}:{PAGE}:120"]; snap(f"page{page + 1}")
        for k in range(1, min(3, knobs - 3 * page) + 1):
            pa, pb = KNOB[k]
            a += ["-turn", f"{t}:{pa}:{pb}:{UP[k] * dirs[3 * page + k - 1]}"]; snap(f"p{page + 1}k{k}")
    return a, snaps


def run(emu: Path, fw: Path, zdl: bytes, dirs: list[int], d: Path) -> dict:
    d.mkdir(parents=True, exist_ok=True)
    for f in d.glob("*"):
        f.unlink()
    for p in PARTS[:3]:
        (d / p).write_bytes((fw / p).read_bytes())
    img = replace_file((fw / PARTS[3]).read_bytes(), TARGET, zdl)
    assert read_file(img, TARGET) == zdl
    (d / PARTS[3]).write_bytes(img)
    ev, snaps = events(dirs)
    secs = (snaps[-1][1] + 600) / 1000
    cmd = [str(emu), str(d / PARTS[0]), "-q", "-flashfast", "-spilimit", "1:50", "-sine", "220", "0.3",
           "-out", "out.wav", *ev, "-s", f"{secs:.1f}"]
    with open(d / "out.txt", "w") as o:
        subprocess.run(cmd, cwd=d, stdout=o, stderr=subprocess.STDOUT, timeout=3600)
    log = (d / "out.txt").read_text(errors="replace")
    for p in PARTS:
        (d / p).unlink()
    return {"dir": d, "snaps": snaps, "halted": "halted=0" not in log,
            "errors": [l for l in log.splitlines() if "ERROR" in l or "fatal" in l.lower()][:5],
            "png": [(d / f"s{i:02d}.png").read_bytes() if (d / f"s{i:02d}.png").exists() else b"" for i in range(len(snaps))],
            "db": levels(d / "out.wav", snaps)}


def levels(path: Path, snaps) -> list[float]:
    """RMS dB of the 300 ms before each snap (after the event settled)."""
    try:
        w = wave.open(str(path))
    except (OSError, wave.Error):
        return []
    rate = w.getframerate()
    x = array("h", w.readframes(w.getnframes()))
    out = []
    for _, ms in snaps:
        e = int(ms / 1000 * rate) * 2
        seg = x[max(0, e - int(0.3 * rate) * 2):e]
        rms = math.sqrt(sum(v * v for v in seg) / max(1, len(seg))) / 32768
        out.append(round(20 * math.log10(rms + 1e-12), 2))
    return out


def body_differs(a: bytes, b: bytes) -> bool:
    """Snaps differ below the name/page-tab strip."""
    if a == b:
        return False
    from PIL import Image, ImageChops   # only needed when the bytes differ
    import io
    ia, ib = (Image.open(io.BytesIO(x)).convert("L") for x in (a, b))
    box = (0, HEADER, ia.width, ia.height)
    return ia.size != ib.size or ImageChops.difference(ia.crop(box), ib.crop(box)).getbbox() is not None


def judge(name: str, old: dict, new: dict) -> bool:
    ok = True
    labels = [s[0] for s in new["snaps"]]
    for tag, r in (("old", old), ("new", new)):
        if r["halted"] or r["errors"]:
            print(f"  {tag}: HALT/ERROR {r['errors']}"); ok = False
        if not all(r["png"]):
            print(f"  {tag}: missing snaps"); ok = False
        if r["png"][1] == r["png"][0]:
            print(f"  {tag}: effect-type press did not change the screen"); ok = False
        # the footswitch does not redraw the parameter screen; off/on is judged by old==new audio
        stuck = [labels[i] for i in range(2, len(labels))
                 if labels[i] not in ("off", "on") and r["png"][i] == r["png"][i - 1]]
        if stuck:
            print(f"  {tag}: screen unchanged after {stuck}"); ok = False
    body = [body_differs(a, b) for a, b in zip(old["png"], new["png"])]
    diff = [l for l, d in zip(labels, body) if d]
    head = [l for l, d, a, b in zip(labels, body, old["png"], new["png"]) if not d and a != b]
    print(f"  screens old==new: {len(labels) - len(diff)}/{len(labels)}" + (f"  differ: {diff}" if diff else "")
          + (f"  (header strip only: {head})" if head else ""))
    if diff:
        ok = False
    dd = [round(abs(a - b), 2) for a, b in zip(old["db"], new["db"])]
    print(f"  audio dB new:  " + " ".join(f"{l}={v}" for l, v in zip(labels, new["db"])))
    print(f"  audio |old-new| max {max(dd, default=0)} dB")
    if not dd or max(dd) > 0.5:
        ok = False
    print(f"  {name}: {'PASS' if ok else 'FAIL'}   ({new['dir']})")
    return ok


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("effects", nargs="*", default=["KickKill", "DJFilter", "Takeoff"])
    ap.add_argument("--old", default="origin/main", help="git ref for the old ZDLs (its dist/)")
    ap.add_argument("--emu", default=os.environ.get("ZOOM_EMU", str(TEMP / "emu" / "build" / "c6xboot.exe")))
    ap.add_argument("--fw", default=os.environ.get("ZOOM_FW", str(TEMP / "fwc" / "stock")))
    ap.add_argument("--out", default=str(TEMP / "emu_handler_test"))
    a = ap.parse_args()
    emu, fw, out = Path(a.emu), Path(a.fw), Path(a.out)
    if not emu.exists() or not all((fw / p).exists() for p in PARTS):
        print(f"SKIP: emulator ({emu}) or stock firmware parts ({fw}) not found")
        return 0
    jobs = []
    for name in a.effects:
        new = (ROOT / "dist" / f"{name}.ZDL").read_bytes()
        old = subprocess.run(["git", "show", f"{a.old}:dist/{name}.ZDL"], cwd=ROOT, capture_output=True, check=True).stdout
        k = knob_dirs(ROOT / "dist" / f"{name}.ZDL")
        jobs += [(name, "old", old, k), (name, "new", new, k)]
    with ThreadPoolExecutor(int(os.environ.get("JOBS", 6))) as ex:
        res = list(ex.map(lambda j: run(emu, fw, j[2], j[3], out / j[0] / j[1]), jobs))
    by = {(j[0], j[1]): r for j, r in zip(jobs, res)}
    ok = True
    for name in a.effects:
        print(f"{name} ({len(jobs[[j[0] for j in jobs].index(name)][3])} knobs)")
        ok &= judge(name, by[(name, "old")], by[(name, "new")])
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
