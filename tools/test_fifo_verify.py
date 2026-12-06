"""Actual SDCC Z80 FIFO verifier under digital write/read fault injection.
No COM, ESP, SD or GUI access. Not a signal-integrity simulation.
"""
import os
from pathlib import Path
import re
import struct
import unittest

os.environ.setdefault('AUDIUS_DIAG_BUILD', str(Path(__file__).resolve().parents[1]/'build/fifo-diag'))
import test_bus_fence as harness
from test_video_watchdog import RAM_CMD, WP


class Board(harness.Board):
    def __init__(self):
        super().__init__()
        self.inject = None
        self.target = None
        self.previous = 0
        self.read_hit = False

    def output(self, port, value):
        if port & 255 == 0x57 and self.ctrl == 7 and len(self.tx) >= 3 and self.tx[0] & 0x80:
            address, original = self.ptr, value
            if self.inject == 'delay' and RAM_CMD <= address < RAM_CMD+4096:
                if address >= self.target: value = (self.previous & 1)*128 | (value >> 1)
                self.previous = original
            if self.inject == 'byte' and address == self.target: value ^= 1
            if self.inject == 'wp' and address == WP: value ^= 4
        super().output(port, value)

    def input(self, port):
        address = self.ptr-1
        value = super().input(port)
        if (self.inject == 'read' and not self.read_hit and port & 255 == 0x57 and
                self.ctrl == 7 and self.tx and not self.tx[0] & 0x80 and address == self.target):
            self.read_hit = True
            return value ^ 1
        return value

    def queue(self, data):
        assert len(data) % 4 == 0
        for word, in struct.iter_unpack('<I', data): self.call('_ft_c', word)

    def evidence(self, label):
        return bytes.fromhex(re.search(rb'AV:Q'+label+rb' ([0-9A-F]+)', bytes(self.uart))[1].decode())


class Tests(unittest.TestCase):
    def test_build_identity_in_crc_valid_uart_reply(self):
        b = Board().boot()
        self.assertIn(b'verify=01', b.remote(1, 'P')[1])

    def test_normal_small_and_full_buffer(self):
        b = Board().boot()
        for size in (4, 28, 32, 36, 1024):
            before = b.load(WP, 2)
            data = bytes((i*37+3) & 255 for i in range(size))
            b.queue(data); b.call('_ft_flush')
            self.assertEqual(b.load(WP, 2), (before+size)&4095)
            self.assertEqual(b.value('_spi_guard', 1), 0)
        self.assertNotIn(b'AV:Q ', b.uart)

    def test_same_serial_bit_delay_caught_before_publication(self):
        b = Board().boot()
        data = bytes.fromhex('3BFFFFFF04000000949A0A00000000003BFFFFFF0500000000400B0000000000')
        b.queue(data)
        b.inject, b.target = 'delay', RAM_CMD+8
        b.call('_ft_flush')
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertEqual(b.load(WP, 2), 0)
        self.assertEqual(b.evidence(b'E'), data[:16])
        self.assertNotEqual(b.evidence(b'1'), data[:16])
        self.assertEqual(b.evidence(b'1'), b.evidence(b'2'))
        self.assertIn(b'AV:Q kind=01 addr=308000 len=10 old=0000 next=0020', b.uart)
        # No writes or automatic repair after the fault, including another flush.
        before = len(b.writes)
        b.queue(data); b.call('_ft_flush'); b.call('_ft_init')
        self.assertEqual(len(b.writes), before)

    def test_transient_read_retains_both_samples_and_stops(self):
        b = Board().boot(); data = bytes(range(32)); b.queue(data)
        b.inject, b.target = 'read', RAM_CMD+7
        b.call('_ft_flush')
        self.assertTrue(b.read_hit)
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertEqual(b.load(WP, 2), 0)
        self.assertNotEqual(b.evidence(b'1'), data[:16])
        self.assertEqual(b.evidence(b'2'), data[:16])

    def test_wrap_second_fragment_not_published_on_failure(self):
        b = Board().boot()
        for size in (1024, 1024, 1024, 1008):
            b.queue(bytes(size)); b.call('_ft_flush')
        self.assertEqual(b.load(WP, 2), 4080)
        data = bytes(range(64)); b.queue(data)
        b.inject, b.target = 'byte', RAM_CMD+8
        b.call('_ft_flush')
        self.assertEqual(b.load(WP, 2), 4080)
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertEqual(b.evidence(b'E'), data[16:32])
        self.assertIn(b'AV:Q kind=01 addr=308000 len=10 old=0FF0 next=0030', b.uart)

    def test_clean_ring_wrap(self):
        b = Board().boot()
        for size in (1024, 1024, 1024, 1008):
            b.queue(bytes(size)); b.call('_ft_flush')
        data = bytes(range(64)); b.queue(data); b.call('_ft_flush')
        self.assertEqual(b.load(WP, 2), 48)
        self.assertEqual(b.value('_spi_guard', 1), 0)
        self.assertEqual(bytes(b.mem[RAM_CMD+((4080+i)&4095)] for i in range(64)), data)

    def test_short_tail_is_not_overread_in_evidence(self):
        b = Board().boot(); b.queue(bytes([17, 18, 19, 20]))
        b.inject, b.target = 'byte', RAM_CMD+3; b.call('_ft_flush')
        self.assertEqual(b.evidence(b'E'), bytes([17, 18, 19, 20]))
        self.assertEqual(b.evidence(b'1'), bytes([17, 18, 19, 21]))
        self.assertEqual(b.load(WP, 2), 0)

    def test_publication_corruption_is_labelled_after_write(self):
        b = Board().boot(); b.queue(bytes(range(16))); b.inject = 'wp'
        b.call('_ft_flush')
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertIn(b'AV:Q kind=02 addr=3020FC len=02 old=0000 next=0010', b.uart)
        self.assertEqual(b.evidence(b'E'), b'\x10\x00')
        self.assertEqual(b.evidence(b'1'), b'\x14\x00')


if __name__ == '__main__':
    unittest.main(verbosity=2)
