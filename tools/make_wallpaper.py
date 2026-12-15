"""Draws the launcher wallpaper, assets/menu.png.

Usage: python tools/make_wallpaper.py   (needs Pillow)

Everything here is drawn from scratch: an archipelago -- islands in a sea, one
world each, with items travelling between them along dotted arcs -- under a
sky with clouds, and the title in Luckiest Guy (assets/LuckiestGuy-Regular.ttf,
Apache 2.0). No game art and no Archipelago logo are used. The launcher scales the image to cover the
window and puts its menu at the bottom right, so the title sits top-left of
centre and the bottom right is kept quiet.
"""
import math
import pathlib
import random

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONT = ROOT / "assets" / "LuckiestGuy-Regular.ttf"
OUT = ROOT / "assets" / "menu.png"
W, H = 1920, 1080
random.seed(7)


def vertical_gradient(size, top, bottom):
    w, h = size
    img = Image.new("RGB", size)
    px = img.load()
    for y in range(h):
        t = y / (h - 1)
        c = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
        for x in range(w):
            px[x, y] = c
    return img


def clouds(size):
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for cx, cy, scale in [(260, 210, 1.2), (980, 140, 0.9), (1560, 260, 1.3), (620, 430, 0.8),
                          (1320, 520, 0.7), (120, 600, 0.9), (1800, 620, 0.8)]:
        for _ in range(9):
            r = random.uniform(45, 95) * scale
            x = cx + random.uniform(-120, 120) * scale
            y = cy + random.uniform(-25, 25) * scale
            d.ellipse([x - r, y - r * 0.8, x + r, y + r * 0.8], fill=(255, 255, 255, 150))
    return layer.filter(ImageFilter.GaussianBlur(14))


def hill(size, base, amp, phase, freq, colour, shade):
    w, h = size
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    pts = [(0, h)]
    for x in range(0, w + 8, 8):
        y = base - amp * math.sin(x * freq + phase) - amp * 0.4 * math.sin(x * freq * 2.3 + phase * 1.7)
        pts.append((x, y))
    pts.append((w, h))
    d.polygon(pts, fill=colour)
    # A darker band along the top edge, for some depth.
    rim = [(x, y + 18) for x, y in pts[1:-1]]
    d.line(rim, fill=shade, width=10, joint="curve")
    return layer


def note(d, x, y, s, fill, outline):
    """An eighth note: a tilted head, a stem and a flag."""
    head = [x - 14 * s, y - 10 * s, x + 14 * s, y + 10 * s]
    stem_x = x + 11 * s
    d.line([(stem_x, y), (stem_x, y - 62 * s)], fill=outline, width=round(9 * s))
    d.line([(stem_x, y), (stem_x, y - 62 * s)], fill=fill, width=round(4 * s))
    d.ellipse(head, fill=fill, outline=outline, width=round(3 * s))
    d.line([(stem_x, y - 62 * s), (stem_x + 22 * s, y - 40 * s), (stem_x + 18 * s, y - 22 * s)],
           fill=outline, width=round(9 * s), joint="curve")
    d.line([(stem_x, y - 62 * s), (stem_x + 22 * s, y - 40 * s), (stem_x + 18 * s, y - 22 * s)],
           fill=fill, width=round(4 * s), joint="curve")


def title(img, text, font_size, centre, fill, outline, shadow):
    font = ImageFont.truetype(str(FONT), font_size)
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    box = d.textbbox((0, 0), text, font=font, stroke_width=font_size // 9)
    x = centre[0] - (box[2] - box[0]) / 2
    y = centre[1] - (box[3] - box[1]) / 2
    sh = Image.new("RGBA", img.size, (0, 0, 0, 0))
    ImageDraw.Draw(sh).text((x + 10, y + 14), text, font=font, fill=shadow,
                            stroke_width=font_size // 9, stroke_fill=shadow)
    img.alpha_composite(sh.filter(ImageFilter.GaussianBlur(6)))
    d.text((x, y), text, font=font, fill=fill, stroke_width=font_size // 9, stroke_fill=outline)
    img.alpha_composite(layer)


def sea(size, top):
    w, h = size
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    grad = vertical_gradient((w, h - top), (64, 170, 214), (20, 84, 150)).convert("RGBA")
    layer.paste(grad, (0, top))
    d = ImageDraw.Draw(layer)
    for row in range(14):
        y0 = top + 18 + row * row * 2.4 + row * 10
        for x0 in range(-60, w, 150):
            x = x0 + (row % 2) * 75 + random.uniform(-20, 20)
            d.arc([x, y0, x + 60 + row * 3, y0 + 14 + row], 200, 340, fill=(200, 236, 250, 120), width=3)
    return layer


def island(layer, cx, cy, r, palm):
    d = ImageDraw.Draw(layer)
    d.ellipse([cx - r * 1.25, cy - r * 0.22, cx + r * 1.25, cy + r * 0.34], fill=(120, 200, 230, 150))  # shallows
    d.ellipse([cx - r * 1.05, cy - r * 0.2, cx + r * 1.05, cy + r * 0.24], fill=(240, 214, 150))        # sand
    d.pieslice([cx - r * 0.85, cy - r * 0.75, cx + r * 0.85, cy + r * 0.45], 180, 360, fill=(84, 170, 72))
    d.ellipse([cx - r * 0.85, cy - r * 0.2, cx + r * 0.85, cy + r * 0.12], fill=(84, 170, 72))
    d.pieslice([cx - r * 0.45, cy - r * 0.62, cx + r * 0.6, cy + r * 0.2], 180, 360, fill=(104, 190, 86))
    if palm:
        bx, by = cx + r * 0.35, cy - r * 0.45
        d.line([(bx, by), (bx + r * 0.08, by - r * 0.7)], fill=(120, 80, 40), width=max(3, round(r * 0.07)))
        tx, ty = bx + r * 0.08, by - r * 0.7
        for ang in (200, 240, 300, 340, 20):
            a = math.radians(ang)
            d.line([(tx, ty), (tx + math.cos(a) * r * 0.45, ty + math.sin(a) * r * 0.25 + r * 0.08)],
                   fill=(46, 130, 50), width=max(3, round(r * 0.08)))


def arc_path(a, b, lift):
    pts = []
    for i in range(41):
        t = i / 40
        x = a[0] + (b[0] - a[0]) * t
        y = a[1] + (b[1] - a[1]) * t - lift * 4 * t * (1 - t)
        pts.append((x, y))
    return pts


def sparkle(d, x, y, s, fill):
    d.polygon([(x, y - s), (x + s * 0.3, y - s * 0.3), (x + s, y), (x + s * 0.3, y + s * 0.3),
               (x, y + s), (x - s * 0.3, y + s * 0.3), (x - s, y), (x - s * 0.3, y - s * 0.3)], fill=fill)


def main() -> None:
    img = vertical_gradient((W, H), (58, 120, 214), (190, 230, 250)).convert("RGBA")
    img.alpha_composite(clouds((W, H)))
    horizon = 640
    img.alpha_composite(sea((W, H), horizon))

    # Islands, far (small, high) to near (big, low); one world each.
    isles = [(300, 690, 70, True), (760, 670, 48, False), (1180, 700, 60, True), (1620, 680, 52, False),
             (520, 860, 120, True), (1080, 900, 96, False), (1660, 880, 110, True), (160, 990, 90, False)]
    land = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    for cx, cy, r, palm in isles:
        island(land, cx, cy, r, palm)
    shadow = land.split()[3].point(lambda a: 90 if a else 0)
    img.alpha_composite(Image.merge("RGBA", (shadow.point(lambda _: 10),) * 3 + (shadow,)).filter(ImageFilter.GaussianBlur(10)),
                        (6, 10))
    img.alpha_composite(land)

    # Items travelling between worlds: dotted arcs, each with a note on it.
    links = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(links)
    tops = {i: (cx, cy - r * 0.9) for i, (cx, cy, r, _) in enumerate(isles)}
    for a, b, lift, t_note in [(0, 4, 160, 0.45), (4, 5, 130, 0.62), (1, 2, 140, 0.8), (5, 6, 200, 0.35),
                               (2, 3, 150, 0.55), (7, 4, 170, 0.5)]:
        pts = arc_path(tops[a], tops[b], lift)
        for i in range(0, len(pts) - 1, 2):
            d.line([pts[i], pts[i + 1]], fill=(255, 255, 255, 220), width=6)
        nx, ny = pts[round(t_note * 40)]
        note(d, nx, ny + 20, 0.8, (255, 205, 60), (110, 62, 20))
    for x, y, sz in [(690, 560, 14), (980, 600, 10), (1380, 560, 12), (300, 560, 9), (1760, 600, 10)]:
        sparkle(d, x, y, sz, (255, 250, 210, 230))
    img.alpha_composite(links)

    title(img, "BANJO-TOOIE", 180, (920, 210), (255, 214, 64), (96, 44, 14), (30, 30, 60, 150))
    title(img, "RECOMPILED", 112, (920, 370), (255, 128, 46), (96, 44, 14), (30, 30, 60, 150))
    title(img, "ARCHIPELAGO", 76, (920, 485), (255, 255, 255), (28, 70, 130), (20, 30, 60, 140))
    img.convert("RGB").save(OUT, optimize=True)
    print(f"wrote {OUT} ({W}x{H})")


if __name__ == "__main__":
    main()
