# Draws the SI Screensaver icon (SI monogram + play badge) and writes SIScreensaver.ico
from PIL import Image, ImageDraw, ImageFont, ImageFilter

FONT = "/usr/share/fonts/opentype/inter/Inter-ExtraBold.otf"

def render(size, badge=True, setup=False):
    S = 1024
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    # diagonal gradient purple -> pink
    grad = Image.new("RGBA", (S, S))
    gp = grad.load()
    a, b = (91, 33, 182), (236, 72, 153)
    for y in range(S):
        for x in range(0, S):
            t = (x + y) / (2 * S - 2)
            gp[x, y] = tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3)) + (255,)
    mask = Image.new("L", (S, S), 0)
    m = 40 if size > 32 else 0
    ImageDraw.Draw(mask).rounded_rectangle((m, m, S - m, S - m), radius=220 if size > 32 else 150, fill=255)
    img.paste(grad, (0, 0), mask)

    d = ImageDraw.Draw(img)
    fs = 500 if badge else 680
    font = ImageFont.truetype(FONT, fs)
    text = "SI"
    l, t, r, btm = d.textbbox((0, 0), text, font=font)
    tx = (S - (r - l)) / 2 - l - (70 if badge else 0)
    ty = (S - (btm - t)) / 2 - t - (90 if badge else 0)
    # soft shadow
    sh = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(sh).text((tx + 14, ty + 18), text, font=font, fill=(40, 0, 60, 140))
    img.alpha_composite(sh.filter(ImageFilter.GaussianBlur(16)))
    d.text((tx, ty), text, font=font, fill="white")

    if badge:
        cx, cy, rad = 790, 790, 150
        g = 30
        d.ellipse((cx - rad - g, cy - rad - g, cx + rad + g, cy + rad + g), fill=(226, 66, 150))
        d.ellipse((cx - rad, cy - rad, cx + rad, cy + rad), fill="white")
        pink = (219, 39, 119)
        if setup:   # download arrow for the installer
            d.rectangle((cx - 28, cy - 95, cx + 28, cy + 5), fill=pink)
            d.polygon([(cx - 80, cy - 5), (cx + 80, cy - 5), (cx, cy + 75)], fill=pink)
            d.rectangle((cx - 85, cy + 85, cx + 85, cy + 108), fill=pink)
        else:
            p = 60
            d.polygon([(cx - p * 0.8, cy - p * 1.1), (cx - p * 0.8, cy + p * 1.1), (cx + p * 1.25, cy)],
                      fill=pink)
    return img.resize((size, size), Image.LANCZOS)

sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
for name, setup in (("SIScreensaver", False), ("SIScreensaverSetup", True)):
    # small sizes keep the badge for setup so it is distinguishable
    imgs = [render(s, badge=s >= (24 if setup else 40), setup=setup) for s in sizes]
    imgs[-1].save(name + ".ico", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
    imgs[-1].save(name + "-icon.png")
