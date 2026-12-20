from PIL import Image, ImageDraw, ImageFont

CHARS = [chr(c) for c in range(32, 127)]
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

for i, ch in enumerate(CHARS):
    cx, cy = (i % COLS) * CW, (i // COLS) * CH
    d.text((cx + 1, cy + 2), ch, font=font, fill=(255, 255, 255, 255))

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
