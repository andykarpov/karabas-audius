"""Run the actual SDCC-linked Z80 watchdog against a fault-injected FT SPI model.

No ESP/SD/hardware access. Requires the project's existing Python z80 module.
The model covers digital registers, bus pipelining and missing clocks, not HDMI
PLL lock, electrical faults or real monitor compatibility.
"""
from pathlib import Path
import re
import sys
import os
import z80

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from ihxsplit import read_ihx

BUILD = Path(os.environ.get('AUDIUS_DIAG_BUILD', ROOT/'build'))
IMAGE = read_ihx(BUILD / 'audius.ihx')
SYMS = {name: int(value, 16) for value, name in re.findall(
    r'^\s+([0-9A-F]{8})\s+(_\w+)\s', (BUILD / 'audius.map').read_text(), re.M)}
ID, FRAMES, CLOCK, CPU, HCYCLE, PCLK = 0x302000, 0x302004, 0x302008, 0x302020, 0x30202c, 0x302070
RP, WP = 0x3020f8, 0x3020fc
RAM_DL, RAM_CMD, DLSWAP, CMD_DL = 0x300000, 0x308000, 0x302054, 0x302100
STOP = 0x1fff


class Board:
    def __init__(self):
        self.cpu = z80.Z80Machine()
        for address, byte in IMAGE.items():
            if address < 0x10000 or address >> 16 == 3:
                self.cpu.memory[address & 0xffff] = byte
        self.reg = bytearray(0x1000)
        self.reg[0] = 0x7c
        self.mem = {}
        self.swap_stuck = self.dl_corrupt = self.marker_drop = False
        self.ctrl, self.tx, self.pending, self.ptr = 3, [], 0, 0
        self.elapsed = self.ftclock = self.frame_count = self.frame_fraction = 0
        self.active = self.respond = self.tick_running = self.frame_running = True
        self.reset_unfreezes = True
        self.reset_clears_cpu = True
        self.consume = True
        self.uart_ready, self.dlab = True, False
        self.uart = bytearray()
        self.writes, self.ports, self.hosts = [], [], []
        # Per-transaction FRAMES overrides: None means the real running counter.
        self.frame_reads, self.frame_override = [], None
        self.cpu.set_output_callback(self.output)
        self.cpu.set_input_callback(self.input)

    def store(self, address, value, size=1):
        offset = address - ID
        self.reg[offset:offset+size] = value.to_bytes(size, 'little')

    def load(self, address, size=1):
        return int.from_bytes(self.reg[address-ID:address-ID+size], 'little')

    def word(self, address):
        return sum(self.mem.get(address+i, 0) << (8*i) for i in range(4))

    def consume_commands(self):
        # Minimal marker/swap execution for the watchdog test, not a renderer.
        rp, wp = self.load(RP, 2), self.load(WP, 2)
        left = (wp - rp) & 4095
        while left >= 4:
            words = [self.word(RAM_CMD + ((rp+4*i) & 4095)) for i in range(4)]
            step = 4
            if words[0] == 0xffffff1a and left >= 16 and words[2] == 4:
                if not self.marker_drop:
                    for i in range(4):
                        self.mem[words[1]+i] = (words[3] >> (8*i)) & 255
                step = 16
            elif words[0] == 0xffffff01:
                self.store(DLSWAP, 2)
            rp = (rp + step) & 4095
            left -= step
        self.store(RP, wp, 2)

    def output(self, port, value):
        if port & 255 == 0x77:
            if self.ctrl == 7 and value != 7 and len(self.tx) == 3:
                cmd = self.tx[0]
                self.hosts.append(cmd)
                if cmd == 0x43:
                    self.active = False
                    self.frame_count = self.frame_fraction = 0
                    if self.reset_clears_cpu:
                        self.store(CPU, 0)
                    if self.reset_unfreezes:
                        self.frame_running = True
                elif cmd == 0:
                    self.active = True
                elif cmd == 0x42:
                    self.active = False
            self.ctrl = value
            if value == 7:
                self.tx, self.pending = [], 0
                self.frame_override = None
        elif port & 255 == 0x57 and self.ctrl == 7:
            self.tx.append(value)
            if len(self.tx) == 3:
                self.ptr = ((self.tx[0] & 0x3f) << 16) | (self.tx[1] << 8) | self.tx[2]
                if self.ptr == FRAMES and not self.tx[0] & 0x80 and self.frame_reads:
                    self.frame_override = self.frame_reads.pop(0)
            elif len(self.tx) > 3 and self.tx[0] & 0x80:
                self.writes.append((self.ptr, value))
                if self.respond and ID <= self.ptr < ID + len(self.reg):
                    self.store(self.ptr, value)
                    if self.ptr == WP + 1 and self.consume:
                        self.consume_commands()
                elif self.respond:
                    self.mem[self.ptr] = value ^ (1 if self.dl_corrupt and self.ptr == RAM_DL else 0)
                self.ptr += 1
        elif port == 0xfbef:
            self.dlab = bool(value & 0x80)
        elif port == 0xf8ef and not self.dlab:
            self.uart.append(value)
        elif port in (0x00af, 0x2aaf):
            self.ports.append((port, value))

    def input(self, port):
        if port & 255 == 0x77:
            return self.ctrl
        if port == 0xfdef:
            return 0x20 if self.uart_ready else 0
        if port & 255 == 0x57 and self.ctrl == 7:
            answer = self.pending
            if self.respond and ID <= self.ptr < ID + len(self.reg):
                if self.frame_override is not None and FRAMES <= self.ptr < FRAMES + 4:
                    self.pending = (self.frame_override >> ((self.ptr - FRAMES) * 8)) & 255
                else:
                    self.pending = self.load(self.ptr)
            elif self.respond:
                self.pending = self.mem.get(self.ptr, 0)
            else:
                self.pending = 0xff
            self.ptr += 1
            return answer
        return 0xff

    def advance(self, cycles):
        self.elapsed += cycles
        if self.tick_running:
            tick = (self.elapsed // 286720) & 0xffff
            self.cpu.set_memory_block(SYMS['_ticks'], tick.to_bytes(2, 'little'))
        if self.active:
            self.ftclock = (self.ftclock + cycles * 4) & 0xffffffff
            if self.load(PCLK) and self.frame_running:
                self.frame_fraction += cycles * 60
                count, self.frame_fraction = divmod(self.frame_fraction, 14000000)
                self.frame_count = (self.frame_count + count) & 0xffffffff
                if count and not self.swap_stuck:
                    self.store(DLSWAP, 0)
        self.store(CLOCK, self.ftclock, 4)
        self.store(FRAMES, self.frame_count, 4)

    def call(self, name, argument=0, banked=False, limit=240000000):
        c = self.cpu
        c.pc, c.sp = SYMS[name] & 0xffff, 0x3f00
        c.set_memory_block(c.sp, STOP.to_bytes(2, 'little') + bytes(3) + bytes([argument & 255]))
        c.a = argument & 255
        c.de, c.hl = argument & 0xffff, argument >> 16
        c.set_breakpoint(STOP)
        total = 0
        while total < limit:
            c.ticks_to_stop = 20000
            event = c.run()
            used = 20000 - c.ticks_to_stop
            self.advance(used)
            total += used
            if event & 2 and c.pc == STOP:
                c.clear_breakpoint(STOP)
                return c.a
        raise AssertionError(f'{name} did not return: pc={c.pc:04x}, cycles={total}')

    def frames(self):
        self.call('_ft_frames')
        return self.cpu.de | (self.cpu.hl << 16)

    def value(self, name, size=2, offset=0):
        address = (SYMS[name] & 0xffff) + offset
        return int.from_bytes(self.cpu.memory[address:address+size], 'little')

    def boot(self):
        assert self.call('_ft_init') == 1
        self.call('_video_init', banked=True)
        if b'AV:B' not in self.uart:
            assert not self.uart and self.value('_video_hold', 1) == 0
        assert self.load(PCLK) == 2
        return self


def main():
    b = Board().boot()
    start = b.frames()
    assert b.call('_ft_wait_frame', start) == 1
    assert b.frames() > start
    count = len(b.writes)
    b.advance(14000000)
    assert b.call('_video_check', banked=True) == 0
    assert len(b.writes) == count, 'Healthy polling must not write FT registers'
    print('PASS normal video: frame pacing and read-only health checks')

    for bad_second in (False, True):
        q = Board().boot()
        q.frames()
        q.advance(14000000)
        before = q.value('_ft_frame_diag', offset=14)
        q.frame_reads = [None, q.frame_count + 512] if bad_second else [q.frame_count + 512]
        start = q.frames()
        assert q.value('_ft_frame_diag', offset=14) == before + 1
        assert q.call('_ft_wait_frame', start) == 1
        assert q.frames() < 100, 'A rejected sample must not jump UI time'
    print('PASS one corrupt FRAMES read (+512), first or second transaction: rejected, no false stall')

    q = Board().boot()
    q.advance(140000000)
    start = q.frames()
    q.frame_reads = [q.frame_count - 256]
    assert q.frames() == start
    assert q.call('_ft_wait_frame', start) == 1
    print('PASS one backward FRAMES read: rejected without resetting the baseline')

    q = Board().boot()
    q.frames()
    q.frame_reads = [q.frame_count + 512] * 2
    poisoned = q.frames()
    assert poisoned >= 512
    assert q.frames() == poisoned
    assert q.value('_ft_frame_diag', offset=16) == 1
    assert q.call('_ft_wait_frame', poisoned) == 1
    assert poisoned < q.frames() < poisoned + 5
    print('PASS previously poisoned baseline: rebase monotonically and resume NEW physical frames')

    q = Board().boot()
    q.frame_reads = [q.frame_count + 512] * 2
    poisoned = q.frames()
    q.frame_running = False
    assert q.call('_ft_wait_frame', poisoned) == 0
    print('PASS rebasing alone does not count as a new physical frame')

    q.frame_running = True
    q.frame_count = 0
    q.advance(0)
    previous = q.frames()
    assert q.call('_ft_wait_frame', previous) == 1
    assert q.frames() >= previous
    q.frame_count = 0xfffffffe
    q.advance(0)
    q.frames()
    q.frame_count = 0
    q.advance(0)
    previous = q.frames()
    assert q.call('_ft_wait_frame', previous) == 1
    assert q.frames() >= previous
    print('PASS unsolicited raw counter reset and 32-bit rollover: monotonic UI time, no false stall')

    q = Board().boot()
    count = len(q.writes)
    ports = len(q.ports)
    assert q.call('_video_restore', 3, banked=True) == 2
    assert len(q.writes) == count and len(q.ports) == ports
    assert q.value('_video_restarts') == 0 and q.value('_video_cancels') == 1
    assert b'AV:A why=03' in q.uart and b'AV:V base=302020' in q.uart
    print('PASS already-live raster: cancel recovery without FT writes or TS output changes')

    q = Board().boot()
    assert q.call('_video_restore', 7, banked=True) == 1
    assert q.value('_video_restarts') == 1 and q.value('_video_probes') == 1
    assert q.value('_video_cancels') == 0
    print('PASS manual F5 reason: force diagnostic rebuild even with healthy FRAMES')

    q = Board().boot()
    q.store(PCLK, 0)
    assert q.call('_video_restore', 3, banked=True) == 1
    assert q.value('_video_probes') == 1 and q.value('_video_ui_commits') == 0
    assert b'AV:P why=00' in q.uart and b'AV:U' not in q.uart
    assert q.word(RAM_DL) == 0x02202020
    q.store(CMD_DL, 256, 2)         # represents the freshly generated UI list
    assert q.call('_video_ui_ready', 1, banked=True) == 1
    assert q.value('_video_ui_commits') == 1 and b'AV:U why=00' in q.uart
    print('PASS separate raster, direct diagnostic pattern and confirmed UI stages')

    for kind in ('dl_corrupt', 'swap_stuck'):
        q = Board().boot()
        setattr(q, kind, True)
        q.store(PCLK, 0)
        assert q.call('_video_restore', 3, banked=True) == 0
        assert q.value('_video_probes') == q.value('_video_ui_commits') == 0
        assert b'AV:E why=05' in q.uart
    print('PASS corrupt diagnostic list / unacknowledged swap: no false recovery success')

    for kind in ('not_drawn', 'bad_pointer', 'marker_drop', 'swap_stuck'):
        q = Board().boot()
        q.store(CMD_DL, 256, 2)
        if kind == 'bad_pointer':
            q.store(CMD_DL, 0x2004, 2)
        elif kind == 'marker_drop':
            q.marker_drop = True
        elif kind == 'swap_stuck':
            q.swap_stuck = True
            q.store(DLSWAP, 2)
        assert q.call('_video_ui_ready', kind != 'not_drawn', banked=True) == 0
        assert q.value('_video_ui_commits') == 0 and b'AV:E why=06' in q.uart
        assert q.ports[-1] == (0x00af, 0x20)
    print('PASS failed draw, invalid UI size, missing FIFO marker, stuck UI swap: fail closed')

    b.store(HCYCLE, 777, 2)
    b.advance(15000000)
    assert b.call('_video_check', banked=True) == 0
    b.store(HCYCLE, 888, 2)
    b.advance(15000000)
    assert b.call('_video_check', banked=True) == 0
    assert not b.load(CPU)
    print('PASS transient timing mismatch: no reset')

    b.store(PCLK, 0)
    start = b.frames()
    before = b.elapsed
    assert b.call('_ft_wait_frame', start) == 0
    assert b.elapsed - before < 14000000
    assert b.call('_video_restore', 3, banked=True) == 1
    assert b.load(PCLK) == 2
    assert b'AV:F why=03' in b.uart and b'pclk=00' in b.uart and b'AV:R' in b.uart
    after = b.frames()
    assert start <= after < start + 300, (start, after)
    print('PASS PCLK=0: bounded timeout, pre-reset evidence, raster restart, monotonic UI time')

    # Replay the two distinct register patterns from the real board logs.
    for timings, gpio_dir in (
            ([0x0d00, 0, 0x0700, 0, 7, 0, 0x4d, 0, 0x0fbf, 0], 0),
            ([0xe4, 0xa, 0xd4, 0xa, 0xf4, 0xa, 0xf4, 0, 0, 0], 0x2900)):
        q = Board().boot()
        for i, value in enumerate(timings):
            q.store(HCYCLE + 4*i, value, 2)
        q.store(PCLK, 0)
        q.store(0x302098, gpio_dir, 2)
        q.store(0x30209c, 0x008f, 2)
        q.store(RP, 0x0fff, 2)
        assert q.call('_ft_wait_frame', q.frames()) == 0
        assert q.call('_video_restore', 3, banked=True) == 1
        assert [q.load(HCYCLE + 4*i, 2) for i in range(10)] == [888, 248, 640, 24, 132, 525, 44, 480, 9, 11]
        assert q.load(PCLK) == 2 and q.load(0x302098, 2) == 0x8000
        assert q.load(RP, 2) == q.load(WP, 2) == 0
    print('PASS both real-board corrupt register patterns: complete mode/FIFO restoration in model')

    b.store(HCYCLE, 777, 2)
    for expected in (0, 2):
        b.advance(15000000)
        assert b.call('_video_check', banked=True) == expected
    assert b.call('_video_restore', 2, banked=True) == 1
    assert b.load(HCYCLE, 2) == 888
    print('PASS persistent corrupt timing while FRAMES still runs: detected and restored')

    b.store(CPU, 7)
    for expected in (0, 4):
        b.advance(15000000)
        assert b.call('_video_check', banked=True) == expected
    assert b.call('_video_restore', 4, banked=True) == 1
    assert b.load(CPU) == 0
    print('PASS persistent CPURESET=7 despite running frames: detected and restored')

    q = Board().boot()
    q.store(CPU, 7)
    q.reset_clears_cpu = False
    assert q.call('_video_restore', 4, banked=True) == 0
    assert b'AV:E why=04' in q.uart
    print('PASS CPURESET stuck through restart: fail boundedly, no false success')

    b.frame_running = False
    assert b.call('_ft_wait_frame', b.frames()) == 0
    assert b.call('_video_restore', 3, banked=True) == 1
    print('PASS frozen raster with PCLK=2: recovery after clock restart')

    b.tick_running = b.frame_running = False
    assert b.call('_ft_wait_frame', b.frames()) == 0
    b.consume = False
    b.call('_ft_cmd', 0xffffff00)
    b.call('_ft_flush')
    before = b.elapsed
    while not b.call('_ft_idle'):
        assert b.elapsed - before < 160000000
    assert b.load(RP, 2) == b.load(WP, 2) == 0
    print('PASS stopped IRQ and raster/FIFO: CPU budgets still expire')

    b = Board().boot()
    b.respond = False
    assert b.call('_video_restore', 1, banked=True) == 0
    assert b'AV:E' in b.uart
    assert b.ports[-2:] == [(0x00af, 0x20), (0x2aaf, 1)]
    print('PASS absent FT: recovery fails boundedly and retains TS video')
    b.respond = True
    assert b.call('_video_restore', 1, banked=True) == 1
    assert b.value('_video_cancels') == 0
    print('PASS FT returns after failed restart: force full restore, never skip required asset reload')

    b = Board()
    b.uart_ready = False
    b.call('_video_init', banked=True)
    assert not b.uart
    print('PASS stuck UART: diagnostics cannot deadlock the player')


if __name__ == '__main__':
    main()
