"""TekKick cover: the live meter (src/custom/common/zdl_meter.h) under a 16-row title.

The meter is one beat of the output level, a scope that restarts on each kick and follows the tempo
(1.5 rows a dB: top row +9.5 dB, bottom about -22 dB): the attack at the left, how long the tail rings
(Decay), the rumble filling the gap (Rumble, ducked) and the overall level. Stock firmware shows frame A: the title over an empty meter.

Run from anywhere:  py src/custom/tekkick/make_cover.py
Writes title.txt (rows 0..15, '#' = black: a black band, white TEKKICK between two speaker
cabinets), covers/TekKick.json (frame A) and cover_preview.png next to this script.
"""
import json, math, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]                            # src/custom/tekkick -> repo root
sys.path.insert(0, str(ROOT / "build"))
sys.path.insert(0, str(ROOT / "src" / "airwindows" / "common"))
import custom_covers as cc

NAME, FOLDER, BAR = "TekKick", "tekkick", 16
H, ST, W = 12, 2, 8                               # title letters: height, stroke, width


def glyph(ch):
    """Pixels (x, y) of one block letter at the origin; returns (pixels, width)."""
    p = set()
    def box(x0, y0, x1, y1):
        p.update((x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1))
    if ch == 'T':
        box(0, 0, W - 1, ST - 1); c = (W - ST) // 2; box(c, 0, c + ST - 1, H - 1); return p, W
    if ch == 'E':
        m = (H - ST) // 2
        box(0, 0, ST - 1, H - 1); box(0, 0, W - 1, ST - 1); box(0, m, W - 3, m + ST - 1); box(0, H - ST, W - 1, H - 1)
        return p, W
    if ch == 'I':
        box(0, 0, ST - 1, H - 1); return p, ST
    if ch == 'C':
        box(0, 1, ST - 1, H - 2); box(1, 0, W - 1, ST - 1); box(1, H - ST, W - 1, H - 1); return p, W
    if ch == 'K':
        box(0, 0, ST - 1, H - 1)
        for y in range(H):                        # arm up-right, leg down-right, meeting at the middle
            x = ST + round(abs(y - (H - 1) / 2) * (W - ST - 1) / ((H - 1) / 2))
            box(x, y, min(x + ST - 1, W - 1), y)
        return p, W
    raise ValueError(ch)


def title():
    white = set()
    text = "TEKKICK"
    width = sum(glyph(ch)[1] for ch in text) + 2 * (len(text) - 1)
    x0 = (128 - width) // 2
    for ch in text:
        p, w = glyph(ch)
        white.update((x0 + x, 2 + y) for x, y in p)
        x0 += w + 2
    for cx0 in (3, 111):                          # a speaker cabinet each side, 14 x 14, a woofer in it
        for x in range(14):
            for y in range(14):
                d = math.hypot(x - 6.5, y - 6.5)
                if x in (0, 13) or y in (0, 13) or 3.6 <= d <= 4.6 or d <= 1.2:
                    white.add((cx0 + x, 1 + y))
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
    from lcd_render import sheet
    # preview = stock frame A | a sketch of a live frame (one kick, its tail, rumble; the real one is the C meter)
    live = cc.meter_frame(t, by, tags, [min(64, round(BAR + 6 + x * 0.25)) if x < 88 else 46 for x in range(128)])
    sheet([c.pixels, live.pixels], str(HERE / "cover_preview.png"), cols=2)
