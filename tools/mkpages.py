#!/usr/bin/env python3
"""A file as SPG pages: its size (4 bytes, little endian) then the file, in 16 KB pages.

  mkpages.py OUTDIR FIRST_PAGE FILE   ->  OUTDIR/pageXX.bin from FIRST_PAGE (hex)
"""
import os, struct, sys


def main():
    out, first, path = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
    data = open(path, 'rb').read()
    blob = struct.pack('<I', len(data)) + data
    os.makedirs(out, exist_ok=True)
    for k in range(0, len(blob), 0x4000):
        open(os.path.join(out, 'page%02x.bin' % (first + k // 0x4000)), 'wb').write(blob[k:k + 0x4000])
    print('%s: %d bytes in pages #%02X..#%02X' % (path, len(data), first, first + (len(blob) - 1) // 0x4000))


if __name__ == '__main__':
    main()
