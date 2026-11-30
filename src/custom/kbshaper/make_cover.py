"""KBShaper cover: the envelope's shape (src/custom/common/zdl_meter.h) under a 16-row title.

The meter draws one beat of the volume envelope as a line (full volume = two rows under the title,
silence = row 57), with a dotted cursor running through it over a 16th-note grid numbered 1..4; kbshaper.c draws it live. Stock firmware shows frame A: the
title over an empty meter.

Run from anywhere:  py src/custom/kbshaper/make_cover.py
Writes title.txt (rows 0..15, '#' = black: a black band, white KBSHAPER between two small envelope
shapes), covers/KBShaper.json (frame A), cover_preview.png and live_still.png next to this script.
"""
import json, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]                            # src/custom/kbshaper -> repo root
sys.path.insert(0, str(ROOT / "build"))
sys.path.insert(0, str(ROOT / "src" / "airwindows" / "common"))
import custom_covers as cc

NAME, FOLDER, BAR = "KBShaper", "kbshaper", 16
LETTERS = {                                       # 4 x 6, drawn 2x: 8 x 12, stroke 2
    "K": ["#..#", "#.#.", "##..", "##..", "#.#.", "#..#"],
    "B": ["###.", "#..#", "###.", "#..#", "#..#", "###."],
    "S": [".###", "#...", ".##.", "...#", "...#", "###."],
    "H": ["#..#", "#..#", "####", "#..#", "#..#", "#..#"],
    "A": [".##.", "#..#", "#..#", "####", "#..#", "#..#"],
    "P": ["###.", "#..#", "#..#", "###.", "#...", "#..."],
    "E": ["####", "#...", "###.", "#...", "#...", "####"],
    "R": ["###.", "#..#", "#..#", "###.", "#.#.", "#..#"],
}
DIGITS = [[".#.", "##.", ".#.", ".#.", "###"], ["##.", "..#", ".#.", "#..", "###"],
          ["##.", "..#", ".#.", "..#", "##."], ["#.#", "#.#", "###", "..#", "..#"]]
DEF = {"att": 0, "hold": 16, "cut": 10, "depth": 100, "gap": 50, "rise": 30, "curve": 70}


def env(t, k, bpm=140.0):
    """kbshaper.c ks_g in double: the gain at t beats after the trigger, knobs as screen values."""
    b = bpm / 60000.0
    a, h, c = k["att"] * 0.5 * b, k["hold"] * 5.0 * b, (k["cut"] * 2.0 if k["cut"] else 1.0) * b
    fl, gap, rise, s = 1 - k["depth"] / 100, k["gap"] / 100, k["rise"] / 100, 2 ** ((k["curve"] - 50) * 0.08)
    t1, t2, t3 = a, a + h, a + h + c
    t4 = max(gap, t3)
    if t < t1: return t / a
    if t < t2: return 1.0
    if t < t3: return 1 - (1 - fl) * (t - t2) / c
    if t < t4: return fl
    if t < t4 + rise:
        x = (t - t4) / rise
        return fl + (1 - fl) * x / (x + s * (1 - x))
    return 1.0


def shape_line(c, k, cursor=None):
    """draw the envelope on canvas c as kbshaper.c ks_wave does: per column a line from the last
    column's row to this one's, the cursor column dotted (even rows)."""
    y0, bot = BAR + 2, 57
    rows = [y0 + int((1 - env(x / 128, k)) * (bot - y0) + 0.5) for x in range(128)]
    for x in range(128):
        q = rows[x - 1] if x else rows[x]
        for y in range(min(q, rows[x]), max(q, rows[x]) + 1):
            c.pixels[y][x] = 1
        if x == cursor:
            for y in range(y0, bot + 1, 2):
                c.pixels[y][x] = 1
        elif x and x % 32 == 0:                   # 16th-note grid: every 4th row
            for y in range(y0, bot + 1):
                if y % 4 == 0:
                    c.pixels[y][x] = 1
    for d, glyph in enumerate(DIGITS):            # step numbers 1..4 under the grid, rows 59..63
        for y, line in enumerate(glyph):
            for i, ch in enumerate(line):
                if ch == "#":
                    c.pixels[59 + y][32 * d + 15 + i] = 1
    return c


def title():
    white = set()
    text = "KBSHAPER"
    x0 = (128 - (len(text) * 8 + (len(text) - 1) * 2)) // 2
    for ch in text:
        for y, line in enumerate(LETTERS[ch]):
            for x, c in enumerate(line):
                if c == "#":
                    white.update((x0 + 2 * x + i, 2 + 2 * y + j) for i in (0, 1) for j in (0, 1))
        x0 += 10
    for cx0 in (2, 112):                          # a small envelope each side: up, hold, cut, swell, 14 x 12
        prof = [11, 1, 1, 1, 1, 9, 11, 11, 11, 10, 8, 5, 2, 1]
        for x, top in enumerate(prof):
            for y in range(top, 12):
                white.add((cx0 + x, 2 + y))
    return ["".join("." if (x, y) in white else "#" for x in range(128)) for y in range(BAR)]


if __name__ == "__main__":
    t = title()
    (HERE / "title.txt").write_text("\n".join(t) + "\n")
    print("wrote", HERE / "title.txt")
    m = json.loads((HERE / "manifest_pedal.json").read_text(encoding="utf-8"))
    by, tags = cc.meter_geometry(FOLDER, [p["default"] for p in m["params"]])
    c = cc.meter_frame(cc.meter_title(FOLDER), by, tags)
    out = ROOT / "src" / "airwindows" / "common" / "covers" / (NAME + ".json")
    out.write_text(json.dumps({"name": NAME, "w": 128, "h": 64, "grid": c.pixels}))
    print("wrote", out)
    from lcd_render import sheet, save_png
    live = shape_line(cc.meter_frame(t, by, tags), DEF, cursor=80)     # the defaults, mid-swell
    save_png(live.pixels, str(HERE / "live_still.png"))
    sheet([c.pixels, live.pixels], str(HERE / "cover_preview.png"), cols=2)
    print("wrote", HERE / "live_still.png", "and", HERE / "cover_preview.png")
