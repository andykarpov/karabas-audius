#!/usr/bin/env python3
"""UI fonts for the FT812: a TTF at one pixel size -> two L4 fonts (codes 0..127 and 128..255 of
tools/codepage.py), each a 148-byte metric block + 128 glyph cells (one handle holds 128 glyphs),
both for CMD_SETFONT2 with first character 0: with 128 unreal-ng drew no glyph or wrong ones. The
high font has code c in cell c - 128, and code #80 (А) in cell #7F (a 0 would end the string;
#FF has no glyph): src/font.c turns the codes of a high run into cells the same way.

  mkfont.py OUT.bin SIZE_PX FONT.ttf [FALLBACK.ttf ...]

OUT.bin = the low font (metric block + cells), then the high font, each padded to 4 bytes.
The pointer field of each metric block holds the offset of its cells in the file; the Z80 adds
the RAM_G address when it loads the file (src/font.c). Glyph cells: L4, stride = ceil(w / 2),
the antialiased glyph drawn by Pillow on the baseline at ascent; widths = the advances.
"""
import struct, sys, os
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
from codepage import table

L4 = 2


def has_glyph(font, ch):
    """a glyph of its own, not the .notdef box: compared with a code point no font has"""
    if ch == ' ':
        return True
    try:
        m = font.getmask(ch)
        return m.getbbox() is not None and bytes(m) != bytes(font.getmask(chr(0x10FFFD)))
    except Exception:
        return False


def main():
    out, size, paths = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    fonts = [ImageFont.truetype(p, size) for p in paths]
    cp = table()
    asc, desc = fonts[0].getmetrics()
    height = asc + desc
    pick, adv = {}, {}
    for code, ch in cp.items():
        f = next((f for f in fonts if has_glyph(f, ch)), None)
        if f is None:
            sys.exit('no glyph for U+%04X' % ord(ch))
        pick[code] = f
        adv[code] = max(1, round(f.getlength(ch)))
    # the cell: wide enough for the advance and for the ink (italic overhang, wide glyphs)
    width = 1
    for code, ch in cp.items():
        bb = pick[code].getbbox(ch)
        width = max(width, adv[code], bb[2] if bb else 0)
    width = min(width, 255)
    stride = (width + 1) // 2
    blob = b''
    for half in (0, 1):
        widths = bytearray(128)
        cells = bytearray()
        for i in range(128):
            code = i if not half else (0x80 if i == 0x7F else (0x100 if i == 0 else 128 + i))
            img = Image.new('L', (stride * 2, height), 0)
            if code in cp:
                widths[i] = min(adv[code], 255)
                ImageDraw.Draw(img).text((0, 0), cp[code], font=pick[code], fill=255)
            px = img.load()
            for y in range(height):
                for x in range(0, stride * 2, 2):
                    cells.append((px[x, y] >> 4) << 4 | (px[x + 1, y] >> 4))
        cells_off = len(blob) + 148
        ptr = cells_off
        block = bytes(widths) + struct.pack('<IIIII', L4, stride, width, height, ptr)
        part = block + bytes(cells)
        part += bytes(-len(part) % 4)
        blob += part
    open(out, 'wb').write(blob)
    print('%s: %d px, cell %dx%d, %d bytes' % (out, size, width, height, len(blob)))


if __name__ == '__main__':
    main()
