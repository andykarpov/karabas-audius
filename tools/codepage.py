"""The 8-bit code page of the UI fonts: one place for the font generator (mkfont.py) and the
UTF-8 -> code table of the Z80 (mkcp.py -> src/cp_table.h).

0x20..0x7E ASCII; 0x80..0xAF and 0xE0..0xF1 the Cyrillic of CP866 / CP1125 (the PS/2 decoder of
src/kbd.c gives these for the JCUKEN layout); 0xF2..0xFF CP1125 (Є є Ї ї Ґ ґ І і ...);
0xB0..0xDF, the box drawing of CP866, here typography and Latin letters with marks that track
titles use. A character not here is shown as '?' (emoji are dropped).
"""

CYR_UP = [chr(c) for c in range(0x0410, 0x0430)]          # А..Я
CYR_LO1 = [chr(c) for c in range(0x0430, 0x0440)]         # а..п
CYR_LO2 = [chr(c) for c in range(0x0440, 0x0450)]         # р..я

B0_DF = list('…—–«»“”‘’•♪©®™€£' 'éèêëáàâäóòôöúùüñ' 'çíìîïßÉÁÓÖÜÑøåæ×')
F0_FF = list('ЁёЄєЇїҐґІі·√№°■')   # #FF: no glyph (its high font cell holds #80, src/font.c)


def table():
    """code -> unicode character (str) for every code that has a glyph"""
    t = {c: chr(c) for c in range(0x20, 0x7F)}
    for i, ch in enumerate(CYR_UP + CYR_LO1):
        t[0x80 + i] = ch
    for i, ch in enumerate(B0_DF):
        t[0xB0 + i] = ch
    for i, ch in enumerate(CYR_LO2):
        t[0xE0 + i] = ch
    for i, ch in enumerate(F0_FF):
        t[0xF0 + i] = ch
    assert len(B0_DF) == 48 and len(F0_FF) == 15
    return t


if __name__ == '__main__':
    t = table()
    print(len(t), 'codes')
    print(''.join(t[c] for c in sorted(t) if c >= 0x80))
