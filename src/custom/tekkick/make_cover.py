"""Generate src/airwindows/common/covers/TekKick.json (128x64 cover override).

A free-party sound system wall (four cabinets, a big woofer in each) on the left, TEK over KICK
in the pack's square block font on the right. Knob row: custom_covers._draw_knob_row.

Run from anywhere:  py src/custom/tekkick/make_cover.py
The build (custom_covers.make_cover) picks the JSON up automatically.
Also writes cover_preview.png next to this script (LCD look, build/lcd_render.py).
"""
import json, math, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]        # src/custom/tekkick/make_cover.py -> repo root
sys.path.insert(0, str(ROOT / "build"))
sys.path.insert(0, str(ROOT / "src" / "airwindows" / "common"))
from screen_image import Canvas
import custom_covers as cc

NAME = "TekKick"
LABELS = ['Drive', 'Punch', 'Boom']
ART_H = 36                                        # rows 0..35; the knob labels start at 37
H, ST = 15, 3                                     # letter height, stroke


def glyph(ch):
    """Pixels (x, y) of one block letter at the origin; returns (pixels, width)."""
    p = set()
    def box(x0, y0, x1, y1):
        p.update((x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1))
    if ch == 'T':
        box(0, 0, 10, ST - 1); box(4, 0, 4 + ST - 1, H - 1); return p, 11
    if ch == 'E':
        box(0, 0, ST - 1, H - 1); box(0, 0, 9, ST - 1); box(0, 6, 7, 6 + ST - 1); box(0, H - ST, 9, H - 1); return p, 10
    if ch == 'I':
        box(0, 0, ST - 1, H - 1); return p, ST
    if ch == 'C':
        box(0, 1, ST - 1, H - 2); box(1, 0, 9, ST - 1); box(1, H - ST, 9, H - 1); return p, 10
    if ch == 'K':
        box(0, 0, ST - 1, H - 1)
        for y in range(H):                        # arm up-right, leg down-right, meeting at the middle
            x = 3 + round(abs(y - (H - 1) / 2) * 7 / ((H - 1) / 2))
            box(x, y, min(x + ST - 1, 10), y)
        return p, 11
    raise ValueError(ch)


def word(text, x0, top):
    out = set()
    for ch in text:
        p, w = glyph(ch)
        out.update((x0 + x, top + y) for x, y in p)
        x0 += w + 2
    return out


def build():
    c = Canvas()
    ink = set()
    for cx0 in (0, 24):                           # the wall: 2 x 2 cabinets, 22 x 17 each
        for cy0 in (1, 18):
            ink.update((cx0 + x, cy0) for x in range(22))
            ink.update((cx0 + x, cy0 + 16) for x in range(22))
            ink.update((cx0, cy0 + y) for y in range(17))
            ink.update((cx0 + 21, cy0 + y) for y in range(17))
            mx, my = cx0 + 10.5, cy0 + 8
            for x in range(cx0 + 2, cx0 + 20):    # woofer: cone ring, surround ring, dust cap
                for y in range(cy0 + 2, cy0 + 15):
                    d = math.hypot(x - mx, y - my)
                    if 5.6 <= d <= 6.6 or 3.2 <= d <= 3.9 or d <= 1.3:
                        ink.add((x, y))
    ink |= word("TEK", 62, 2)
    ink |= word("KICK", 54, 20)
    for (x, y) in ink:
        if 0 <= x < 128 and 0 <= y < ART_H:
            c.px(x, y)
    cc._draw_knob_row(c, LABELS)
    return c


if __name__ == "__main__":
    c = build()
    out = ROOT / "src" / "airwindows" / "common" / "covers" / (NAME + ".json")
    out.write_text(json.dumps({"name": NAME, "w": 128, "h": 64, "grid": c.pixels}))
    from lcd_render import save_png
    save_png(c.pixels, Path(__file__).resolve().parent / "cover_preview.png")
    print("wrote", out)
