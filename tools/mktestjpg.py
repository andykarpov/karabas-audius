#!/usr/bin/env python3
"""res/test.jpg: a 150x150 baseline JPEG for the CMD_LOADIMAGE test of the skeleton (own drawing,
the size and type of an Audius 150x150 cover).

  mktestjpg.py OUT.jpg
"""
import sys
from PIL import Image, ImageDraw


def main():
    im = Image.new('RGB', (150, 150))
    d = ImageDraw.Draw(im)
    for y in range(150):
        d.line([(0, y), (149, y)], fill=(40 + y, 20, 120 - y // 2))
    d.ellipse([25, 25, 125, 125], outline=(255, 140, 0), width=8)
    d.ellipse([62, 62, 88, 88], fill=(255, 140, 0))
    im.save(sys.argv[1], 'JPEG', quality=85, progressive=False, optimize=False)


if __name__ == '__main__':
    main()
