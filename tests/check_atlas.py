from PIL import Image
im = Image.open("font_atlas.png").convert("RGBA")
assert im.size == (192, 320), im.size

def cell(idx):
    cx, cy = (idx % 16) * 12, (idx // 16) * 20
    return im.crop((cx, cy, cx + 12, cy + 20)).getchannel("A")

# ASCII unchanged: 'A' has ink
assert max(cell(ord("A") - 32).tobytes()) == 255

# U+2500 horizontal line touches both horizontal edges (connects across cells)
box = cell(95)
assert box.getbbox() is not None
assert any(box.getpixel((0, y)) > 0 for y in range(20))
assert any(box.getpixel((11, y)) > 0 for y in range(20))

# U+2502 vertical line (index 95 + 2 = 97) touches top and bottom edges
vert = cell(97)
assert any(vert.getpixel((x, 0)) > 0 for x in range(12))
assert any(vert.getpixel((x, 19)) > 0 for x in range(12))

# U+2588 full block is almost a full 12x20 solid
block = cell(223 + 8)
assert sum(1 for v in block.tobytes() if v > 200) >= 200

# U+2591 light shade is a partial pattern
shade = list(cell(223 + 17).tobytes())
assert 0 < sum(1 for v in shade if v > 128) < 240
print("atlas OK")
