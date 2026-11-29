#!/usr/bin/env python3
"""The JSON of `make emujson` as SPG pages: page5f.bin = its size (4 bytes, little endian), then
page60.bin.. = the JSON in 16 KB pieces (src/net.c, TEST_JSON).

  mkjsonpages.py OUTDIR [FILE.json]     (no file: a synthetic trending response, tests/test_audius.py)
"""
import json, os, random, struct, sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tests'))


def main():
    out = sys.argv[1]
    if len(sys.argv) > 2 and sys.argv[2]:
        data = open(sys.argv[2], 'rb').read()
    else:
        from test_audius import track
        r = random.Random(20)
        data = json.dumps({'data': [track(r, i) for i in range(20)]}).encode()
    if len(data) > 16 * 0x4000:
        sys.exit('%d bytes: over 16 pages' % len(data))
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        os.remove(os.path.join(out, f))
    open(os.path.join(out, 'page5f.bin'), 'wb').write(struct.pack('<I', len(data)))
    for k in range(0, len(data), 0x4000):
        open(os.path.join(out, 'page%02x.bin' % (0x60 + k // 0x4000)), 'wb').write(data[k:k + 0x4000])
    print('%d bytes in %d pages' % (len(data), (len(data) + 0x3FFF) // 0x4000))


if __name__ == '__main__':
    main()
