"""No __critical in the Z80 sources.

SDCC saves the interrupt state of a __critical function by LD A,I (P/V = IFF2). A frame interrupt
taken during that instruction makes it read as "off" (the NMOS Z80 flaw; T80 of TS-Conf too), so
the function ends without EI and the frames stop for good: in 1.5.0 before the fix `ticks` froze
after some seconds of playing, every timeout of wait() fell to its loop budget and guard() gave up
a cover GET that still ran (its late READY was taken for the end of the cover ELF). Short atomic
parts use IRQ_OFF / IRQ_ON of src/ts.h.
"""
import os, re, unittest

SRC = os.path.join(os.path.dirname(__file__), '..', 'src')


class NoCritical(unittest.TestCase):
    def test_no_critical(self):
        bad = []
        for d, _, files in os.walk(SRC):
            for f in files:
                if not f.endswith(('.c', '.h', '.s')):
                    continue
                path = os.path.join(d, f)
                with open(path, encoding='utf-8', errors='replace') as fh:
                    for n, line in enumerate(fh, 1):
                        code = line.split('//')[0]
                        if re.search(r'\b__critical\b', code) or re.search(r'\bld\s+a\s*,\s*i\b', code, re.I):
                            bad.append('%s:%d: %s' % (os.path.relpath(path, SRC), n, line.strip()))
        self.assertEqual(bad, [], 'IRQ_OFF / IRQ_ON of ts.h instead:\n' + '\n'.join(bad))


if __name__ == '__main__':
    unittest.main()
