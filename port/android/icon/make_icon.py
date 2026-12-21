"""Builds the launcher icon: original art in the spirit of the title screen (gold-orange lettering over a cave-green
glow, inside a ring of orbs). No game artwork is used. The lettering font is an OFL font from Google Fonts, passed in.

    python make_icon.py <font.ttf> <out dir> [letters]

Writes ic_launcher_foreground.png and ic_launcher_background.png (432 px, the 108 dp adaptive-icon canvas at
xxxhdpi) and preview.png (as a round launcher shows it).
"""
import math
import pathlib
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

S = 432  # 108 dp at 4x
C = S / 2


def radial(size, inner, outer, power=1.0, center=None):
    cx, cy = center or (size / 2, size / 2)
    img = Image.new("RGB", (size, size))
    px = img.load()
    rmax = math.hypot(size / 2, size / 2)
    for y in range(size):
        for x in range(size):
            t = min(1.0, (math.hypot(x - cx, y - cy) / rmax)) ** power
            px[x, y] = tuple(round(a + (b - a) * t) for a, b in zip(inner, outer))
    return img


def background():
    img = radial(S, (78, 122, 96), (8, 22, 20), power=0.8, center=(C, C * 0.92))
    d = ImageDraw.Draw(img, "RGBA")
    # Faint rock streaks.
    for i in range(9):
        a = i * 0.7 + 0.3
        x0, y0 = C + math.cos(a) * 60, C + math.sin(a) * 60
        x1, y1 = C + math.cos(a + 0.4) * 230, C + math.sin(a + 0.4) * 230
        d.line((x0, y0, x1, y1), fill=(150, 190, 160, 14), width=10)
    # The ring with its orbs, inside the 66 dp safe circle so a round mask keeps it.
    r = 118
    d.ellipse((C - r, C - r, C + r, C + r), outline=(20, 30, 24, 200), width=5)
    d.ellipse((C - r + 14, C - r + 14, C + r - 14, C + r - 14), outline=(20, 30, 24, 110), width=2)
    for k in range(8):
        a = -math.pi / 2 + k * math.pi / 4 + math.pi / 8
        ox, oy = C + math.cos(a) * r, C + math.sin(a) * r
        rr = 11 if k % 2 == 0 else 7
        d.ellipse((ox - rr, oy - rr, ox + rr, oy + rr), fill=(18, 26, 22, 235))
        d.ellipse((ox - rr + 3, oy - rr + 3, ox - rr / 3, oy - rr / 3), fill=(120, 150, 130, 90))
    return img.filter(ImageFilter.GaussianBlur(0.6))


def lettering(font_path, text):
    layer = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(layer)
    size = 200
    while True:
        font = ImageFont.truetype(font_path, size)
        box = d.textbbox((0, 0), text, font=font)
        if box[2] - box[0] <= 236 and box[3] - box[1] <= 200:
            break
        size -= 4
    w, h = box[2] - box[0], box[3] - box[1]
    d.text((C - w / 2 - box[0], C - h / 2 - box[1] - 6), text, font=font, fill=255)
    return layer


def foreground(font_path, text):
    mask = lettering(font_path, text)
    # Gold at the top to burnt orange at the bottom, like the logo's lettering.
    grad = Image.new("RGB", (S, S))
    g = ImageDraw.Draw(grad)
    for y in range(S):
        t = min(1, max(0, (y - 120) / 200))
        g.line((0, y, S, y), fill=(round(255 - 30 * t), round(214 - 110 * t), round(90 - 70 * t)))
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    # Dark outline and a soft shadow so it reads on any wallpaper.
    outline = mask.filter(ImageFilter.MaxFilter(13))
    shadow = outline.filter(ImageFilter.GaussianBlur(8))
    out.paste((0, 0, 0, 150), (4, 8), shadow)
    out.paste((38, 18, 6, 255), (0, 0), outline)
    letters = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    letters.paste(grad, (0, 0), mask)
    # A thin light edge along the top of each stroke.
    edge = ImageChops.subtract(mask, mask.transform((S, S), Image.AFFINE, (1, 0, 0, 0, 1, 3)))
    letters.paste((255, 244, 200), (0, 0), edge.point(lambda v: v * 0.8))
    out.alpha_composite(letters)
    return out


def main():
    font_path, out_dir = sys.argv[1], pathlib.Path(sys.argv[2])
    text = sys.argv[3] if len(sys.argv) > 3 else "DC"
    out_dir.mkdir(parents=True, exist_ok=True)
    bg, fg = background(), foreground(font_path, text)
    bg.save(out_dir / "ic_launcher_background.png")
    fg.save(out_dir / "ic_launcher_foreground.png")
    preview = bg.convert("RGBA")
    preview.alpha_composite(fg)
    m = Image.new("L", (S, S), 0)
    ImageDraw.Draw(m).ellipse((18, 18, S - 18, S - 18), fill=255)
    round_icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    round_icon.paste(preview, (0, 0), m)
    round_icon.crop((18, 18, S - 18, S - 18)).save(out_dir / "preview.png")


if __name__ == "__main__":
    main()
