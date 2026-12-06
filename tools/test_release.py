"""Execute release Z80 code: ownership, read5, recovery, IRQs, no UART access.

Digital FT model, not an electrical/HDMI or full renderer test.
"""
import os
from pathlib import Path
import re
import unittest

os.environ.setdefault('AUDIUS_DIAG_BUILD', str(Path(__file__).resolve().parents[1]/'build/release'))
import test_fifo_loop as loop
from test_fifo_loop import Board, base


def net_symbol(name, anchor):
    sym = (Path(os.environ['AUDIUS_DIAG_BUILD'])/'net.sym').read_text()
    offset = lambda n: int(re.search(r'\b'+re.escape(n)+r'\s+([0-9A-F]+) [GR]+', sym)[1], 16)
    return base.SYMS[anchor] - offset(anchor) + offset(name)


class CacheBoard(Board):
    def __init__(self):
        super().__init__()
        self.deleted = []

    def output(self, port, value):
        if (port & 255 == 0x77 and self.ctrl == 0x13 and value != 0x13
                and self.tx[:2] == [1, 0] and self.tx[3] == 0xE3):
            self.deleted.append(self.esp[11])
            self.esp[1] = 1
        super().output(port, value)


class Tests(unittest.TestCase):
    # These are behavioral assertions against the actual linked release image.
    # The shared board rejects ANY access to the diagnostic UART in release.
    test_irqs = loop.Tests.test_fixed_mode2_all_lengths_preserve_irq_state
    test_first_match = loop.Tests.test_first_correct_2_through_5_continues_without_reset
    test_repeated_repair_stack = loop.Tests.test_twenty_separate_repairs_no_limit_and_stack_canary
    test_backoff_wrap_dead_irq = loop.Tests.test_backoff_wrap_and_dead_irq_fallback
    test_failed_reset = loop.Tests.test_failed_reset_retries_later_not_infinite_call
    test_pointer_reset = loop.Tests.test_pointer_reset_failure_cpu_left_asserted_can_recover
    test_bad_redraw = loop.Tests.test_bad_redraw_is_quarantined_then_fresh_frame
    test_completion = loop.Tests.test_bad_completion_never_claims_success_and_can_retry
    test_watchdog = loop.Tests.test_non_fifo_watchdog_fault_enters_loop
    test_ownership = loop.Tests.test_lost_handoff_and_startup_never_reclaimed
    test_counter_wrap = loop.Tests.test_counter_wrap_does_not_reintroduce_limit

    def test_cover_zero_and_255_are_real_handles(self):
        base.SYMS['_test_from_slot'] = net_symbol('_from_slot', '_net_fetch')
        for handle in (0, 255):
            b = CacheBoard().ready()
            header = bytes(16) + (25949).to_bytes(4, 'little') + bytes([handle, 1])
            b.banks[0xc0*16384:0xc0*16384+len(header)] = header
            self.assertEqual(b.call('_test_from_slot', 31, args=bytes(4), stack_prefix=0), 0)
            self.assertEqual(b.grants, [17])
            self.assertEqual(bytes(b.esp[12:15]), bytes([handle])*3)

    def test_cover_eviction_deletes_handle_zero(self):
        base.SYMS['_test_cover_done'] = net_symbol('_cover_done', '_net_fetch')
        b = CacheBoard().ready()
        # Five insertions into the four big-cover slots force eviction of #0.
        for handle in range(5):
            b.cpu.set_memory_block(base.SYMS['_net_job_id'], f'track{handle}'.encode().ljust(16, b'\0'))
            self.assertEqual(b.call('_test_cover_done', 0, reg_l=handle,
                                    args=(25949).to_bytes(4, 'little'), stack_prefix=0), 0)
        self.assertIn(0, b.deleted)

    def test_missing_asset_cannot_use_nonexistent_local_jpeg(self):
        base.SYMS['_test_from_slot'] = net_symbol('_from_slot', '_net_fetch')
        b = CacheBoard().ready()
        header = bytes(16) + (25949).to_bytes(4, 'little') + bytes([0, 1])
        b.banks[0xc0*16384:0xc0*16384+len(header)] = header
        addr = base.SYMS['_zf_asset_ready']
        flag = base.IMAGE[addr+1] | base.IMAGE[addr+2] << 8
        b.cpu.memory[flag] = 0
        before = len(b.writes)
        self.assertEqual(b.call('_test_from_slot', 31, args=bytes(4), stack_prefix=0), 0xFD)
        self.assertEqual(b.deleted, [0])
        self.assertFalse(b.grants)
        self.assertEqual(len(b.writes), before)

    def test_refused_cover_keeps_fifo_recovery(self):
        # The ESP refuses the JPEG before it asks for the bus (READY + 0x106, or an error status):
        # the bus never left the Z80, so a later FIFO fault is still repaired locally, not frozen.
        class ErrorBoard(loop.Board):
            def output(self, port, value):
                d6 = (port & 255 == 0x77 and self.ctrl == 0x13 and value != 0x13
                      and self.tx[:2] == [1, 0] and self.tx[3] == 0xD6)
                super().output(port, value)
                if d6: self.esp[1] = 0x85
        jpeg = loop.Board().ready(); jpeg.mode = 'jpeg'
        for b in (jpeg, ErrorBoard().ready()):
            self.assertEqual(b.cover(), 1)
            self.assertFalse(b.grants)
            b.fault()
            self.assertEqual(b.value('_spi_guard', 1), 3)
            self.assertEqual(b.begin(), 1)
            self.assertEqual(b.call('_video_fifo_finish', b.fresh_frame()), 1)
            self.assertEqual(b.value('_spi_guard', 1), 0)
            self.assertNotIn(0x82, b.controls)

    def test_autostart_no_remote_uart_or_diagnostic_reads(self):
        b = Board().ready()
        self.assertEqual(b.value('_video_hold', 1), 0)
        before = b.spi_ops
        b.call('_video_init')
        self.assertEqual(b.spi_ops, before)
        b.rx.extend(b'!0001 S*0000\n')
        for _ in range(20): self.assertEqual(b.call('_video_remote'), 0)
        self.assertEqual(b.value('_video_hold', 1), 0)
        self.assertTrue(b.rx)
        self.assertFalse(b.uart)
        self.assertEqual(b.cover(), 0)

    def test_five_reads_quarantine_and_backoff(self):
        b = Board().ready(); b.fail5()
        self.assertEqual(len(b.samples), 5)
        self.assertEqual(len({s['writes'] for s in b.samples}), 1)
        self.assertEqual(b.load(base.WP, 2), 0)
        self.assertEqual(b.value('_spi_guard', 1), 3)
        before = b.spi_ops, len(b.writes)
        for _ in range(10): self.assertEqual(b.call('_video_fifo_begin'), 0)
        self.assertEqual((b.spi_ops, len(b.writes)), before)
        self.assertEqual(b.begin(), 1)
        self.assertEqual(b.call('_video_fifo_finish', b.fresh_frame()), 1)
        self.assertFalse(b.uart)

    def test_unresponsive_ft_bounded(self):
        b = Board().ready(); b.fault(); b.respond = False
        before = len(b.writes)
        for _ in range(3): self.assertEqual(b.begin(), 0)
        self.assertEqual(len(b.writes), before)
        self.assertEqual(b.value('_spi_guard', 1), 3)
        b.respond = True
        self.assertEqual(b.begin(), 1)
        self.assertEqual(b.call('_video_fifo_finish', b.fresh_frame()), 1)

    def test_wrap_and_published_pointer_corruption(self):
        b = Board().ready()
        for size in (1024, 1024, 1024, 1008): b.queue(bytes(size)); b.call('_ft_flush')
        b.queue(bytes(range(64))); b.inject, b.target = 'byte', base.RAM_CMD + 8
        b.call('_ft_flush'); b.inject = None
        self.assertEqual(b.load(base.WP, 2), 4080)
        self.assertEqual(b.value('_spi_guard', 1), 3)
        self.assertEqual(b.begin(), 1)
        self.assertEqual(b.call('_video_fifo_finish', b.fresh_frame()), 1)
        b = Board().ready(); b.queue(bytes(16)); b.inject = 'wp'; b.call('_ft_flush')
        self.assertEqual(b.load(base.WP, 2), 20)  # Already published, not prevented.
        self.assertEqual(b.value('_spi_guard', 1), 3)
        b.inject = None
        self.assertEqual(b.begin(), 1)
        self.assertEqual(b.call('_video_fifo_finish', b.fresh_frame()), 1)


if __name__ == '__main__': unittest.main(verbosity=2)
