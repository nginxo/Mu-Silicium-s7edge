# Genera DbgFont.h (font bitmap 8x16, ASCII 32..126) da Consolas. Uso: python gen-font.py SIZE OUT.h [anteprima.png]
import sys
from PIL import Image, ImageDraw, ImageFont
size = int(sys.argv[1]); out = sys.argv[2]
f = ImageFont.truetype("C:/Windows/Fonts/consolab.ttf", size)
rows = []
sheet = Image.new("L", (8*32, 16*3), 0)
for code in range(32, 127):
    im = Image.new("L", (8, 16), 0)
    d = ImageDraw.Draw(im); d.fontmode = "1"
    d.text((0, 0), chr(code), font=f, fill=255)
    px = im.load()
    rows.append([sum((1 << (7-x)) for x in range(8) if px[x, y] > 127) for y in range(16)])
    i = code - 32
    sheet.paste(im, ((i % 32) * 8, (i // 32) * 16))
with open(out, "w", newline="\n") as o:
    o.write("// Generato da build/gen-font.py: font bitmap 8x16, ASCII 32..126, bit 7 = pixel a sinistra.\n")
    o.write("STATIC CONST UINT8 mFont[95][16] = {\n")
    for r in rows:
        o.write("  {" + ",".join("0x%02X" % v for v in r) + "},\n")
    o.write("};\n")
if len(sys.argv) > 3:
    sheet.resize((sheet.width*4, sheet.height*4), Image.NEAREST).save(sys.argv[3])
