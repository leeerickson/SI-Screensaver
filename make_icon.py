# Draws the SI Screensaver icons and writes SIScreensaver.ico / SIScreensaverSetup.ico (+ -icon.png previews).
# Same family as the other studio tools (their tools/studio-icons.js): the navy tile and three spike-tape strips,
# each app leading with its own tape colour and a soft glow of it behind its white mark. The screensaver leads
# with violet and has a crescent moon; the installer adds a pink download badge. 32 px and under skip the glow.
#   python3 make_icon.py   (needs Pillow)
import math
from PIL import Image, ImageDraw, ImageFilter

S = 1024                      # drawn at 2x the 512 design grid, then scaled down
K = S / 512
NAVY, WHITE = (26, 31, 51), (242, 243, 248)
VIOLET = (154, 107, 247)
TAPES = [((92, 142, 248, 58), VIOLET), ((158, 232, 262, 58), (232, 82, 138)), ((110, 322, 246, 58), (27, 168, 188))]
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
    if size > 32:
        # violet glow behind the moon: a soft disc, blurred
        g = Image.new("L", (S, S), 0)
        gd = ImageDraw.Draw(g)
        gx, gy, gr = 392, 138, 50
        gd.ellipse(((gx - gr) * K, (gy - gr) * K, (gx + gr) * K, (gy + gr) * K), fill=150)
        g = g.filter(ImageFilter.GaussianBlur(20 * K))
        tile = Image.new("L", (S, S), 0)
        ImageDraw.Draw(tile).rounded_rectangle((m * K, m * K, (512 - m) * K, (512 - m) * K), radius=100 * K, fill=255)
        from PIL import ImageChops
        img.paste(Image.new("RGBA", (S, S), VIOLET + (255,)), (0, 0), ImageChops.multiply(g, tile))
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

# Mac: the logo the clock shows (full tile, 1024 px), the app icon (tile on
# Apple's 824-on-1024 grid with a soft shadow) and the screensaver's thumbnail
# in System Settings (a small clock screen). Inter is only used for the thumbnail.
import os
os.makedirs("mac/Resources", exist_ok=True)
big = render(1024)
big.save("mac/Resources/logo.png")
icon = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
tile = big.resize((824, 824), Image.LANCZOS)
shadow = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
shadow.paste((0, 0, 0, 110), (100, 112), tile.split()[3])
shadow = shadow.filter(ImageFilter.GaussianBlur(14))
icon.alpha_composite(shadow)
icon.alpha_composite(tile, (100, 100))
icon.save("mac/Resources/AppIcon.png")
try:
    from PIL import ImageFont
    for scale, name in ((1, "thumbnail.png"), (2, "thumbnail@2x.png")):
        W, H = 90 * scale, 58 * scale
        t = Image.new("RGB", (W, H), (0, 0, 0))
        lg = render(256).resize((22 * scale, 22 * scale), Image.LANCZOS)
        t.paste(lg, (8 * scale, 18 * scale), lg)
        d = ImageDraw.Draw(t)
        f1 = ImageFont.truetype("/usr/share/fonts/opentype/inter/Inter-SemiBold.otf", 17 * scale)
        f2 = ImageFont.truetype("/usr/share/fonts/opentype/inter/Inter-Regular.otf", 6 * scale)
        d.text((34 * scale, 15 * scale), "3:42", font=f1, fill=(255, 255, 255))
        d.text((34 * scale, 35 * scale), "Saturday", font=f2, fill=(232, 80, 138))
        t.save("mac/Resources/" + name)
except OSError:
    print("Inter not found: thumbnails not redrawn")
