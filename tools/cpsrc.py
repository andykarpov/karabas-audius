#!/usr/bin/env python3
"""A UTF-8 C source -> the code page of the UI fonts (tools/codepage.py), for SDCC: the strings of
the screens are written in UTF-8 and compiled as codes. A character of a string literal that is
not in the code page is an error; in comments it becomes '?'.   cpsrc.py IN.c OUT.c"""
import os, re, sys
sys.path.insert(0, os.path.dirname(__file__))
from codepage import table

inv = {ch: code for code, ch in table().items()}
src = open(sys.argv[1], encoding='utf-8').read()
out = bytearray()
lit = re.compile(r'"(?:[^"\\\n]|\\.)*"')
pos = 0
for m in lit.finditer(src):
    for part, in_lit in ((src[pos:m.start()], False), (m.group(0), True)):
        for ch in part:
            if ord(ch) < 0x80:
                out.append(ord(ch))
            elif ch in inv:
                # an escape keeps a following hex digit from joining it
                out += (b'\\x%02X""' % inv[ch]) if in_lit else b'?'
            elif in_lit:
                sys.exit('%s: U+%04X not in the code page' % (sys.argv[1], ord(ch)))
            else:
                out.append(ord('?'))
    pos = m.end()
for ch in src[pos:]:
    out.append(ord(ch) if ord(ch) < 0x80 else ord('?'))
open(sys.argv[2], 'wb').write(bytes(out))
