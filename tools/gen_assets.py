#!/usr/bin/env python3
"""Generate the piece and font bitmaps used by ChessDS.

Output: source/gfx/assets.c / assets.h (committed, so building the ROM does
not need Python). Re-run after changing sizes:

    python3 tools/gen_assets.py

Piece sprites are original vector designs; font glyphs come from the DejaVu fonts (Bitstream Vera / DejaVu license, which
allows embedding and redistribution).
"""
import os
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

FONT_DIR = "/usr/share/fonts/truetype/dejavu"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT_C = os.path.join(ROOT, "source", "gfx", "assets.c")
OUT_H = os.path.join(ROOT, "source", "gfx", "assets.h")

PIECE_SIZE = 24
SS = 8                      # supersampling factor
ORDER = ["P", "N", "B", "R", "Q", "K"]  # engine order: pawn .. king


def piece_shapes(p):
    """Original flat piece designs on a 100x100 grid: (body mask, detail lines)."""
    body = Image.new("L", (100, 100), 0)
    d = ImageDraw.Draw(body)
    det = Image.new("L", (100, 100), 0)
    dc = ImageDraw.Draw(det)

    def base():
        d.rounded_rectangle([20, 80, 80, 92], 4, fill=255)
        d.polygon([(30, 80), (70, 80), (62, 64), (38, 64)], fill=255)
        dc.line([(30, 80), (70, 80)], fill=255, width=3)
        dc.line([(36, 65), (64, 65)], fill=255, width=3)

    if p == "P":
        d.ellipse([36, 22, 64, 50], fill=255)
        d.polygon([(34, 82), (66, 82), (56, 46), (44, 46)], fill=255)
        d.rounded_rectangle([24, 80, 76, 92], 4, fill=255)
        dc.line([(28, 81), (72, 81)], fill=255, width=3)
    elif p == "R":
        base()
        d.rectangle([34, 34, 66, 66], fill=255)
        d.rectangle([28, 18, 72, 36], fill=255)
        for x in (38, 54):
            d.rectangle([x, 18, x + 8, 26], fill=0)
        dc.line([(32, 36), (68, 36)], fill=255, width=3)
    elif p == "B":
        base()
        d.ellipse([34, 20, 66, 62], fill=255)
        d.ellipse([45, 8, 55, 18], fill=255)
        dc.line([(44, 30), (58, 44)], fill=255, width=4)
    elif p == "N":
        base()
        d.polygon([(32, 66), (68, 66), (70, 34), (56, 14), (46, 12), (24, 38), (28, 48),
                   (44, 40), (36, 56)], fill=255)
        dc.ellipse([49, 23, 57, 31], fill=255)
    elif p == "Q":
        base()
        d.polygon([(30, 66), (70, 66), (80, 24), (64, 44), (58, 16), (50, 40), (42, 16),
                   (36, 44), (20, 24)], fill=255)
        for x, y in ((20, 24), (42, 16), (58, 16), (80, 24)):
            d.ellipse([x - 6, y - 6, x + 6, y + 6], fill=255)
    elif p == "K":
        base()
        d.rounded_rectangle([26, 32, 74, 66], 12, fill=255)
        d.rectangle([46, 8, 54, 32], fill=255)
        d.rectangle([38, 14, 62, 22], fill=255)
        dc.line([(50, 34), (50, 64)], fill=255, width=3)
    big = PIECE_SIZE * SS
    return body.resize((big, big), Image.LANCZOS), det.resize((big, big), Image.LANCZOS)


def render_piece(p, white):
    """Flat body, thin black outline, soft drop shadow. Returns an RGBA image."""
    big = PIECE_SIZE * SS
    body, det = piece_shapes(p)
    outline = body.filter(ImageFilter.MaxFilter(SS + 1))
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    shadow = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    shadow.paste(Image.new("RGBA", (big, big), (0, 0, 0, 90)), (10, 10), outline)
    im = Image.alpha_composite(im, shadow)
    for mask, color in ((outline, (15, 15, 15)),
                        (body, (248, 248, 248) if white else (58, 58, 66)),
                        (ImageChops.multiply(det, body), (15, 15, 15) if white else (150, 150, 160))):
        layer = Image.new("RGBA", (big, big), color + (0,))
        layer.putalpha(mask)
        im = Image.alpha_composite(im, layer)
    return im.resize((PIECE_SIZE, PIECE_SIZE), Image.LANCZOS)


def rgb15(r, g, b):
    return 0x8000 | ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3)


def pieces():
    """Returns (colors, alphas) for 12 sprites: white P..K then black P..K."""
    colors, alphas = [], []
    for white in (True, False):
        for p in ORDER:
            px = render_piece(p, white).load()
            for y in range(PIECE_SIZE):
                for x in range(PIECE_SIZE):
                    r, g, b, a = px[x, y]
                    colors.append(rgb15(r, g, b) if a else 0)
                    alphas.append((a * 16 + 127) // 255)
    return colors, alphas


def font(path, px, first=32, last=126):
    f = ImageFont.truetype(path, px)
    asc, desc = f.getmetrics()
    h = asc + desc
    w = max(int(round(f.getlength(chr(c)))) for c in range(first, last + 1))
    glyphs = []
    for c in range(first, last + 1):
        im = Image.new("L", (w, h), 0)
        ImageDraw.Draw(im).text((0, 0), chr(c), font=f, fill=255)
        p = im.load()
        row = []
        for y in range(h):
            for x in range(0, w, 2):
                a = p[x, y] >> 4
                b = (p[x + 1, y] >> 4) if x + 1 < w else 0
                row.append(a | (b << 4))
        glyphs.append(row)
    return w, h, glyphs


def emit_array(out, name, data):
    out.append(f"const uint8_t {name}[{len(data)}] = {{")
    for i in range(0, len(data), 24):
        out.append("    " + ",".join(f"0x{b:02x}" for b in data[i:i + 24]) + ",")
    out.append("};")


def main():
    c = ["// Generated by tools/gen_assets.py - do not edit.",
         "// Font glyphs derived from the DejaVu fonts (see LICENSE-DejaVu.txt).",
         '#include "assets.h"', ""]
    h = ["// Generated by tools/gen_assets.py - do not edit.",
         "#ifndef ASSETS_H", "#define ASSETS_H", "#include <stdint.h>", "",
         f"#define PIECE_PX {PIECE_SIZE}",
         "// 12 sprites (white P N B R Q K, then black), PIECE_PX*PIECE_PX each:",
         "// RGB15 color and alpha 0..16 per pixel",
         "extern const uint16_t piece_colors[];",
         "extern const uint8_t piece_alpha[];", ""]
    colors, alphas = pieces()
    c.append(f"const uint16_t piece_colors[{len(colors)}] = {{")
    for i in range(0, len(colors), 12):
        c.append("    " + ",".join(f"0x{v:04x}" for v in colors[i:i + 12]) + ",")
    c.append("};")
    emit_array(c, "piece_alpha", alphas)
    c.append("")

    fonts = [("small", "DejaVuSansMono.ttf", 11),
             ("bold", "DejaVuSansMono-Bold.ttf", 12),
             ("big", "DejaVuSansMono-Bold.ttf", 24)]
    h.append("typedef struct { uint8_t w, h, first, last; const uint8_t *data; } Font;")
    h.append("// glyph data: 4bpp alpha, 2 pixels per byte (low nibble first),")
    h.append("// rows of (w+1)/2 bytes, h rows per glyph")
    for name, file, px in fonts:
        w, hh, glyphs = font(os.path.join(FONT_DIR, file), px)
        flat = [b for g in glyphs for b in g]
        emit_array(c, f"font_{name}_data", flat)
        c.append(f"const Font font_{name} = {{ {w}, {hh}, 32, 126, font_{name}_data }};")
        c.append("")
        h.append(f"extern const Font font_{name};")
    h += ["", "#endif", ""]
    with open(OUT_C, "w") as fp:
        fp.write("\n".join(c) + "\n")
    with open(OUT_H, "w") as fp:
        fp.write("\n".join(h))
    print("wrote", OUT_C, OUT_H)


if __name__ == "__main__":
    main()
