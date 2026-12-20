#!/usr/bin/env python3
"""Draws the LSS icon: a ring of glowing LEDs in the colours of the
rainbow, on a dark tile. Writes lss.ico (the app) and lss-64.png (the
settings page's favicon) next to this script.

    python3 make-icon.py      (needs Pillow)
"""
import colorsys
import math
import os

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
S = 1024  # drawn large, scaled down


def tile():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle((40, 40, S - 40, S - 40), radius=220, fill=255)
    # Dark, a little lighter at the top
    grad = Image.new("RGBA", (S, S))
    gd = ImageDraw.Draw(grad)
    for y in range(S):
        t = y / S
        gd.line([(0, y), (S, y)], fill=(int(24 - 14 * t), int(30 - 18 * t), int(48 - 30 * t), 255))
    img.paste(grad, (0, 0), mask)
    return img, mask


def ring(n=12):
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    dots = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    gd, dd = ImageDraw.Draw(glow), ImageDraw.Draw(dots)
    c, r, d = S / 2, S * 0.30, S * 0.075
    for i in range(n):
        a = -math.pi / 2 + i * 2 * math.pi / n
        x, y = c + r * math.cos(a), c + r * math.sin(a)
        rgb = tuple(int(v * 255) for v in colorsys.hsv_to_rgb(i / n, 0.85, 1.0))
        gd.ellipse((x - d * 2.2, y - d * 2.2, x + d * 2.2, y + d * 2.2), fill=rgb + (150,))
        dd.ellipse((x - d, y - d, x + d, y + d), fill=rgb + (255,))
        dd.ellipse((x - d * 0.45, y - d * 0.45, x + d * 0.45, y + d * 0.45),
                   fill=tuple(min(255, v + 120) for v in rgb) + (255,))
    glow = glow.filter(ImageFilter.GaussianBlur(S * 0.04))
    return Image.alpha_composite(glow, dots)


def main():
    img, mask = tile()
    lights = ring()
    clipped = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    clipped.paste(lights, (0, 0), mask)
    img = Image.alpha_composite(img, clipped)
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    img.resize((256, 256), Image.LANCZOS).save(
        os.path.join(HERE, "lss.ico"), sizes=[(s, s) for s in sizes])
    img.resize((64, 64), Image.LANCZOS).save(os.path.join(HERE, "lss-64.png"))


if __name__ == "__main__":
    main()
