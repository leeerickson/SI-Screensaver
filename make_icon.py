# Draws the SI Screensaver icons and writes SIScreensaver.ico / SIScreensaverSetup.ico (+ -icon.png previews).
# Same family as the other studio tools: Recital Show Player's navy tile and three spike-tape strips; the
# screensaver has a white crescent moon where the Show Player has its spotlight dot, and the installer adds
# a pink download badge.   python3 make_icon.py   (needs Pillow)
import math
from PIL import Image, ImageDraw

S = 1024                      # drawn at 2x the 512 design grid, then scaled down
K = S / 512
NAVY, WHITE = (26, 31, 51), (242, 243, 248)
TAPES = [((92, 142, 248, 58), (244, 194, 0)), ((158, 232, 262, 58), (232, 82, 138)), ((110, 322, 246, 58), (27, 168, 188))]
PINK = (232, 82, 138)


def rot(p, deg, c=(256, 256)):
    a = math.radians(deg)
    x, y = p[0] - c[0], p[1] - c[1]
    return (c[0] + x * math.cos(a) - y * math.sin(a), c[1] + x * math.sin(a) + y * math.cos(a))


def tape(d, x, y, w, h, fill):
    # rounded corners are too small to matter at icon sizes once rotated; a polygon keeps it crisp
    pts = [rot(p, -5) for p in ((x, y), (x + w, y), (x + w, y + h), (x, y + h))]
    d.polygon([(px * K, py * K) for px, py in pts], fill=fill)


def render(size, setup=False):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    m = 16 if size > 24 else 4
    d.rounded_rectangle((m * K, m * K, (512 - m) * K, (512 - m) * K), radius=(100 if size > 24 else 80) * K, fill=NAVY)
    for (x, y, w, h), c in TAPES:
        tape(d, x, y, w, h, c)
    # crescent moon: a white disc with a navy disc taken out of its top right
    moon = Image.new("L", (S, S), 0)
    md = ImageDraw.Draw(moon)
    cx, cy, r = 392, 138, 40
    md.ellipse(((cx - r) * K, (cy - r) * K, (cx + r) * K, (cy + r) * K), fill=255)
    cx2, cy2, r2 = 414, 118, 34
    md.ellipse(((cx2 - r2) * K, (cy2 - r2) * K, (cx2 + r2) * K, (cy2 + r2) * K), fill=0)
    img.paste(Image.new("RGBA", (S, S), WHITE + (255,)), (0, 0), moon)
    if setup:
        bx, by, br = 404, 404, 62
        d.ellipse(((bx - br - 10) * K, (by - br - 10) * K, (bx + br + 10) * K, (by + br + 10) * K), fill=NAVY)
        d.ellipse(((bx - br) * K, (by - br) * K, (bx + br) * K, (by + br) * K), fill=PINK)
        w = 13 * K
        d.line((bx * K, 368 * K, bx * K, 426 * K), fill="white", width=int(w))
        d.line((380 * K, 404 * K, bx * K, 428 * K, 428 * K, 404 * K), fill="white", width=int(w), joint="curve")
        d.line((378 * K, 444 * K, 430 * K, 444 * K), fill="white", width=int(w))
        for x, y in ((bx, 368), (380, 404), (428, 404), (378, 444), (430, 444)):
            d.ellipse(((x - 6.5) * K, (y - 6.5) * K, (x + 6.5) * K, (y + 6.5) * K), fill="white")
    return img.resize((size, size), Image.LANCZOS)


sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
for name, setup in (("SIScreensaver", False), ("SIScreensaverSetup", True)):
    imgs = [render(s, setup=setup) for s in sizes]
    imgs[-1].save(name + ".ico", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
    imgs[-1].save(name + "-icon.png")
