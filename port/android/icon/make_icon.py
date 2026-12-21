"""Builds the launcher icon from the Dark Chronicle logo on white (the user's choice, 2026-12-21): the white is taken
out, the grey ring lines keep their shading, and the logo sits on a cave-green glow sized for the 72 dp a launcher
shows of the 108 dp adaptive canvas.

    python make_icon.py <logo on white.jpg> <out dir>

Writes ic_launcher_foreground.png and ic_launcher_background.png (432 px: 108 dp at xxxhdpi).
"""
import colorsys
import math
import pathlib
import sys

from PIL import Image

S = 432
LOGO_WIDTH = 268  # fits the lettering inside the 66 dp safe circle
CROP = (104, 63, 386, 290)  # the logo within the 480x360 picture


def background():
    img = Image.new("RGB", (S, S))
    px = img.load()
    rmax = math.hypot(S / 2, S / 2)
    for y in range(S):
        for x in range(S):
            t = min(1.0, math.hypot(x - S / 2, y - S * 0.46) / rmax) ** 0.8
            px[x, y] = tuple(round(a + (b - a) * t) for a, b in zip((78, 122, 96), (8, 22, 20)))
    return img


def logo(path):
    src = Image.open(path).convert("RGB").crop(CROP)
    src = src.resize((LOGO_WIDTH, round(src.height * LOGO_WIDTH / src.width)), Image.LANCZOS)
    out = Image.new("RGBA", src.size)
    sp, op = src.load(), out.load()
    for y in range(src.height):
        for x in range(src.width):
            r, g, b = sp[x, y]
            a0 = max(255 - r, 255 - g, 255 - b) / 255  # distance from white: greys become see-through
            s = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)[1]
            a1 = min(1, max(0, (s - 0.18) / 0.2))  # the coloured lettering stays solid
            if a1 >= a0:
                op[x, y] = (r, g, b, round(a1 * 255))
            elif a0 > 0:
                op[x, y] = (*(max(0, min(255, round(255 - (255 - v) / a0))) for v in (r, g, b)), round(a0 * 255))
    return out


def main():
    out_dir = pathlib.Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)
    background().save(out_dir / "ic_launcher_background.png")
    mark = logo(sys.argv[1])
    fg = Image.new("RGBA", (S, S))
    fg.alpha_composite(mark, ((S - mark.width) // 2, (S - mark.height) // 2 + 4))
    fg.save(out_dir / "ic_launcher_foreground.png")


if __name__ == "__main__":
    main()
