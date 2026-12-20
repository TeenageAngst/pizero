from PIL import Image, ImageDraw, ImageFont

CODEPOINTS = (list(range(32, 127)) + list(range(0x2500, 0x2580)) +
              list(range(0x2580, 0x25A0)))
CHARS = [chr(c) for c in CODEPOINTS]
CW, CH = 12, 20
COLS = 16
ROWS = (len(CHARS) + COLS - 1) // COLS
W, H = COLS * CW, ROWS * CH

img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
font = None
for path in [r"C:\Windows\Fonts\consola.ttf", r"C:\Windows\Fonts\cour.ttf",
             r"C:\Windows\Fonts\arial.ttf"]:
    try:
        font = ImageFont.truetype(path, 16)
        print("font:", path)
        break
    except Exception:
        pass
assert font is not None

# Box-drawing glyphs: Consolas lacks 24 of U+2500..U+259F, Cascadia Mono has all
# 160. Size 20 gives an exact 12 px advance ("ls" baseline at y=17 puts the
# single horizontal stroke on rows 9..11 and the vertical stroke on cols 4..6).
boxfont = None
for path in [r"C:\Windows\Fonts\CascadiaMono.ttf",
             r"C:\Windows\Fonts\CascadiaCode.ttf"]:
    try:
        boxfont = ImageFont.truetype(path, 20)
        print("box font:", path)
        break
    except Exception:
        pass
assert boxfont is not None

# Blocks U+2580..U+259F: drawn geometrically so coverage is exact in 12x20.
def block_cell(cp):
    cell = Image.new("RGBA", (CW, CH), (0, 0, 0, 0))
    p = cell.load()

    def fill(x0, y0, x1, y1):
        for y in range(y0, y1):
            for x in range(x0, x1):
                p[x, y] = (255, 255, 255, 255)

    def lower(eighths):          # lower k/8 rows
        h = (CH * eighths) // 8
        fill(0, CH - h, CW, CH)

    def upper(eighths):          # upper k/8 rows
        h = CH - (CH * (8 - eighths)) // 8
        fill(0, 0, CW, h)

    def left(eighths):           # left k/8 cols
        w = (CW * eighths) // 8
        fill(0, 0, w, CH)

    def right(eighths):          # right k/8 cols
        w = CW - (CW * (8 - eighths)) // 8
        fill(CW - w, 0, CW, CH)

    if cp == 0x2580:
        upper(4)
    elif cp == 0x2581: lower(1)
    elif cp == 0x2582: lower(2)
    elif cp == 0x2583: lower(3)
    elif cp == 0x2584: lower(4)
    elif cp == 0x2585: lower(5)
    elif cp == 0x2586: lower(6)
    elif cp == 0x2587: lower(7)
    elif cp == 0x2588: fill(0, 0, CW, CH)
    elif cp == 0x2589: left(7)
    elif cp == 0x258A: left(6)
    elif cp == 0x258B: left(5)
    elif cp == 0x258C: left(4)
    elif cp == 0x258D: left(3)
    elif cp == 0x258E: left(2)
    elif cp == 0x258F: left(1)
    elif cp == 0x2590: right(4)
    elif cp == 0x2591:           # light shade (25%)
        for y in range(CH):
            for x in range(CW):
                if (x % 2 == 0) and (y % 2 == 0):
                    p[x, y] = (255, 255, 255, 255)
    elif cp == 0x2592:           # medium shade (50%)
        for y in range(CH):
            for x in range(CW):
                if (x + y) % 2 == 0:
                    p[x, y] = (255, 255, 255, 255)
    elif cp == 0x2593:           # dark shade (75%)
        for y in range(CH):
            for x in range(CW):
                if not ((x % 2 == 0) and (y % 2 == 0)):
                    p[x, y] = (255, 255, 255, 255)
    elif cp == 0x2594:
        upper(1)
    elif cp == 0x2595:
        right(1)
    elif cp == 0x2596: fill(0, CH // 2, CW // 2, CH)
    elif cp == 0x2597: fill(CW // 2, CH // 2, CW, CH)
    elif cp == 0x2598: fill(0, 0, CW // 2, CH // 2)
    elif cp == 0x2599:
        fill(0, 0, CW // 2, CH // 2); fill(0, CH // 2, CW, CH)
    elif cp == 0x259A:
        fill(0, 0, CW // 2, CH // 2); fill(CW // 2, CH // 2, CW, CH)
    elif cp == 0x259B:
        fill(0, 0, CW, CH // 2); fill(0, CH // 2, CW // 2, CH)
    elif cp == 0x259C:
        fill(0, 0, CW, CH // 2); fill(CW // 2, CH // 2, CW, CH)
    elif cp == 0x259D: fill(CW // 2, 0, CW, CH // 2)
    elif cp == 0x259E:
        fill(CW // 2, 0, CW, CH // 2); fill(0, CH // 2, CW // 2, CH)
    elif cp == 0x259F:
        fill(CW // 2, 0, CW, CH // 2); fill(0, CH // 2, CW, CH)
    return cell

for i, ch in enumerate(CHARS):
    cx, cy = (i % COLS) * CW, (i // COLS) * CH
    cp = CODEPOINTS[i]
    if i < 95:
        d.text((cx + 1, cy + 2), ch, font=font, fill=(255, 255, 255, 255))
    elif cp < 0x2580:
        cell = Image.new("L", (CW, CH), 0)
        ImageDraw.Draw(cell).text((0, 17), ch, font=boxfont, anchor="ls",
                                  fill=255)
        cell = cell.point(lambda v: 255 if v >= 128 else 0)
        white = Image.new("RGBA", (CW, CH), (255, 255, 255, 0))
        white.putalpha(cell)
        img.alpha_composite(white, (cx, cy))
    else:
        img.alpha_composite(block_cell(cp), (cx, cy))

img.save(r"D:\PiZero\font_atlas.png")
px = img.load()
out = ["#ifndef FONT_DATA_H\n#define FONT_DATA_H\n"]
out.append(f"#define FONT_W {W}\n#define FONT_H {H}\n")
out.append(f"#define FONT_CW {CW}\n#define FONT_CH {CH}\n#define FONT_COLS {COLS}\n")
out.append("static const unsigned char font_rgba[]={\n")
for y in range(H):
    out.append(",".join(str(px[x, y][3]) for x in range(W)) + ",\n")
out.append("};\n#endif\n")
open(r"D:\PiZero\font_data.h", "w").write("".join(out))
print("wrote font_data.h", W, "x", H, "glyphs", len(CHARS))
