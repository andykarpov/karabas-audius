"""Execute real SDCC Z80 handoff/UART code with explicit digital SPI fault models.
Not a QEMU/Unreal or electrical test. No production function is replaced.
"""
from collections import deque
import binascii
import json
import os
from pathlib import Path
import re
import unittest
import test_video_watchdog as base
from ihxsplit import read_ihx

OUT = Path(os.environ.get('AUDIUS_DIAG_BUILD', base.ROOT/'build/bus-diag'))
MANIFEST = json.loads((OUT/'manifest.json').read_text())
FPGA_ONLY = MANIFEST.get('fpga_only', False)
RELEASE = MANIFEST.get('mode') == 'release'
base.IMAGE = read_ihx(OUT/'audius.ihx')
base.SYMS = {n: int(v, 16) for v, n in re.findall(
    r'^\s+([0-9A-F]{8})\s+(_\w+)\s', (OUT/'audius.map').read_text(), re.M)}


class Board(base.Board):
    def __init__(self, mode='ok'):
        super().__init__()
        self.banks = bytearray(256*16384)
        for folder in ('pages', 'res'):
            for f in (OUT/folder).glob('page*.bin'):
                pg = int(f.stem[4:], 16); b = f.read_bytes()
                self.banks[pg*16384:pg*16384+len(b)] = b
        self.pages = [0x20, 0x36, 0x37, 0x23]
        self.mode = mode
        self.esp = bytearray(256); self.esp[1] = 1
        self.spi_ops = 0; self.controls = []; self.released = False
        self.granted_at = None; self.grants = []; self.ack = False
        self.rx = deque()
        # Locate the actual static asset_ok through the public accessor's LD A,(nn).
        if not FPGA_ONLY:
            addr = base.SYMS['_zf_asset_ready']
            assert base.IMAGE[addr] == 0x3A
            flag = base.IMAGE[addr+1] | base.IMAGE[addr+2] << 8
            self.cpu.memory[flag] = 1

    def output(self, port, value):
        if RELEASE and port in (0xf8ef, 0xf9ef, 0xfaef, 0xfbef, 0xfdef):
            raise AssertionError('Release must not write the diagnostic UART')
        if port in (0x11af, 0x12af, 0x13af):
            slot = (port >> 8) - 0x10
            old = self.pages[slot]
            self.banks[old*16384:(old+1)*16384] = self.cpu.memory[slot*16384:(slot+1)*16384]
            self.pages[slot] = value
            self.cpu.memory[slot*16384:(slot+1)*16384] = self.banks[value*16384:(value+1)*16384]
            return
        if port & 255 == 0x77:
            self.controls.append(value)
            if self.released and value != 0x82:
                assert self.ack, 'ZX claims/selects before ACK'
            if self.ctrl == 0x13 and value != 0x13 and self.tx[:2] == [1, 0]:
                cmd = self.tx[3]
                if cmd == 0xD6:
                    self.esp[1] = 1 if self.mode == 'jpeg' else 2 if self.mode == 'pre' else 6
                    self.esp[7:11] = (0x106 if self.mode == 'jpeg' else 0).to_bytes(4, 'little')
                    self.esp[0x28:0x2c] = (17).to_bytes(4, 'little')
                if cmd == 0xF2:
                    assert value == 0x82, 'F2 deselected before atomic release'
                    gen = int.from_bytes(bytes(self.tx[10:14]), 'little')
                    self.grants.append(gen)
                    self.granted_at = self.elapsed; self.esp[1] = 2
            if value == 0x82: self.released = True; self.ack = False
            if value == 2: self.released = False
            if value == 0x13: self.tx = []; self.pending = 0; self.ctrl = value; return
        if port & 255 == 0x57:
            self.spi_ops += 1
            assert not self.released, 'SPI clocks while high-Z'
            if self.ctrl == 0x13:
                self.tx.append(value)
                if len(self.tx) >= 4 and self.tx[0] == 1:
                    self.esp[self.tx[1]+len(self.tx)-4] = value
                return
        super().output(port, value)

    def input(self, port):
        if RELEASE and port in (0xf8ef, 0xf9ef, 0xfaef, 0xfbef, 0xfdef):
            raise AssertionError('Release must not read the diagnostic UART')
        if port & 255 == 0x77: return 0x80 if self.ack else 0
        if port == 0xfdef: return 0x20 | bool(self.rx)
        if port == 0xf8ef: return self.rx.popleft() if self.rx else 0
        if port & 255 == 0x57:
            self.spi_ops += 1
            assert not self.released, 'SPI read while high-Z'
            if self.ctrl == 0x13:
                i = len(self.tx)-2
                self.tx.append(255)
                return self.esp[(self.tx[1]+i-2) & 255] if i >= 2 else 0
        return super().input(port)

    def advance(self, cycles):
        super().advance(cycles)
        if self.granted_at is not None and not self.ack:
            delay = 28000000 if self.mode == 'delay' else 140000
            if self.mode not in ('drop', 'pre') and self.elapsed-self.granted_at >= delay:
                self.ack = True
                self.esp[1] = 2 if self.mode == 'result' else 1
                self.esp[7:11] = bytes(4)

    def call(self, name, argument=0, banked=False, limit=2000000000, args=None, stack_prefix=3, reg_l=None):
        addr = base.SYMS[name]; bank = addr >> 16
        # Enter the real bank-switch helper, preserving the ABI shadow too.
        if bank:
            c = self.cpu; c.a = bank; c.sp = 0x3f00
            c.set_memory_block(c.sp, base.STOP.to_bytes(2, 'little'))
            c.pc = base.SYMS.get('set_bank', 0)
            # set_bank is an assembly global without leading underscore.
            m = re.search(r'^\s+([0-9A-F]{8})\s+set_bank\s', (OUT/'audius.map').read_text(), re.M)
            c.pc = int(m[1], 16)
            c.set_breakpoint(base.STOP); c.ticks_to_stop = 10000; c.run(); c.clear_breakpoint(base.STOP)
        c = self.cpu; c.pc = addr & 65535; c.sp = 0x3f00
        c.set_memory_block(c.sp, base.STOP.to_bytes(2, 'little')+bytes(stack_prefix)+(args if args is not None else bytes([argument & 255])))
        c.a = argument & 255; c.de = argument & 65535; c.hl = argument >> 16
        if reg_l is not None: c.l = reg_l
        c.set_breakpoint(base.STOP); total = 0
        while total < limit:
            c.ticks_to_stop = 20000; event = c.run(); used = 20000-c.ticks_to_stop
            self.advance(used); total += used
            if event & 2 and c.pc == base.STOP:
                c.clear_breakpoint(base.STOP); return c.a
        raise AssertionError(f'{name} stuck pc={c.pc:04x} cycles={total}')

    def cover(self):
        return self.call('_zf_asset_cover', args=bytes([9])+ (25949).to_bytes(4, 'little'))

    def remote(self, seq, op, bad=False):
        body = f'!{seq:04X} {op}'.encode()
        crc = binascii.crc_hqx(body, 65535) ^ bad
        self.rx.extend(body+f'*{crc:04X}\n'.encode()); self.uart.clear()
        actions = []
        while self.rx: actions.append(self.call('_video_remote'))
        if self.uart:
            body, crc = bytes(self.uart).strip().rsplit(b'*', 1)
            assert binascii.crc_hqx(body, 65535) == int(crc, 16)
        return actions, bytes(self.uart)


class Tests(unittest.TestCase):
    def test_normal_and_delayed(self):
        for mode in ('ok', 'delay'):
            b = Board(mode); self.assertEqual(b.cover(), 0)
            self.assertEqual(b.grants, [17]); self.assertEqual(b.value('_spi_guard', 1), 0)
            self.assertIn(2, b.controls)

    def test_malformed_no_grant(self):
        b = Board('jpeg'); self.assertEqual(b.cover(), 1)
        self.assertFalse(b.grants); self.assertLess(b.elapsed, 14000000)
        self.assertEqual(b.value('_spi_guard', 1), 0)

    def test_ack_timeout_without_interrupts(self):
        b = Board('drop'); b.tick_running = False
        self.assertEqual(b.cover(), 2)
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertNotIn(2, b.controls)

    def test_tick_rollover_during_handoff(self):
        b = Board('delay'); b.elapsed = 65530*286720; b.advance(0)
        self.assertEqual(b.cover(), 0)
        self.assertEqual(b.value('_spi_guard', 1), 0)

    def test_timeouts_block_every_bus_user(self):
        for mode in ('pre', 'drop', 'result'):
            b = Board(mode); self.assertEqual(b.cover(), 2)
            self.assertEqual(b.value('_spi_guard', 1), 2)
            n = b.spi_ops; controls = len(b.controls)
            b.call('_zf_delete_obj', args=bytes([9]))
            b.call('_zf_audio_state', args=(0x3c00).to_bytes(2,'little'))
            b.call('_ft_wr8', argument=base.PCLK)
            b.call('_ft_rd8', argument=base.ID)
            b.call('_ft_init'); b.call('_video_restore', 3)
            b.call('_disk_initialize', 0); b.call('_disk_ioctl', 0)
            self.assertEqual(b.spi_ops, n); self.assertEqual(len(b.controls), controls)
            b.ack = True; b.call('_video_bus_hold')
            self.assertEqual(b.value('_spi_guard', 1), 2)
            self.assertEqual(len(b.controls), controls, 'Late ACK must not reclaim')

    def test_uart_crc_retry_and_frozen_status(self):
        b = Board()
        self.assertFalse(b.remote(1, 'J', bad=True)[1])
        self.assertIn(ord('J'), b.remote(1, 'J')[0])
        self.assertNotIn(ord('J'), b.remote(1, 'J')[0])
        self.assertIn(b'ok=00', b.remote(1, 'N')[1])
        b.remote(2, 'S'); self.assertEqual(b.value('_video_hold', 1), 1)
        self.assertIn(b'ok=00', b.remote(3, 'J')[1])
        self.assertIn(b'ok=00', b.remote(3, 'J')[1])
        b.remote(4, 'R'); self.assertEqual(b.value('_video_hold', 1), 0)
        b.cpu.memory[base.SYMS['_spi_guard']] = 2
        n = b.spi_ops
        self.assertIn(b'lock=02', b.remote(5, 'P')[1])
        self.assertIn(b'ok=00', b.remote(6, 'R')[1]); self.assertEqual(b.spi_ops, n)

    def test_boot_reset_allowed_runtime_fault_frozen(self):
        b = Board().boot()
        self.assertEqual(b.value('_spi_guard', 1), 0)
        b.store(base.RP, 4095, 2)
        n = len(b.writes); b.call('_ft_idle')
        self.assertEqual(b.value('_spi_guard', 1), 2)
        self.assertEqual(len(b.writes), n, 'Diagnostic must not reset FIFO on first fault')


if __name__ == '__main__':
    unittest.main(verbosity=2)
