"""Actual linked Z80 unlimited FIFO repair. Digital model, not HDMI/electrical.
Uses the existing marker/swap model; positive tests provide CMD_DL explicitly.
"""
import os
from pathlib import Path
import re
import unittest

os.environ.setdefault('AUDIUS_DIAG_BUILD', str(Path(__file__).resolve().parents[1]/'build/direct-loop2'))
import test_fifo_repair2 as prior
from test_fifo_repair2 import base


def local_addr(name):
    symbols = (Path(os.environ['AUDIUS_DIAG_BUILD'])/'video.sym').read_text()
    offset = lambda n: int(re.search(r'\b'+re.escape(n)+r'\s+([0-9A-F]+) [GR]+', symbols)[1],16)
    return base.SYMS['_video_fifo_state'] - offset('_video_fifo_state') + offset(name)


class Board(prior.Board):
    def ready(self):
        super().ready()
        self.cpu.memory[base.SYMS['_video_hold']] = 0
        return self

    def fault(self):
        self.queue(bytes(range(32)))
        self.inject, self.target = 'byte', base.RAM_CMD + self.load(base.WP, 2)
        self.call('_ft_flush'); self.inject = None

    def begin(self):
        self.advance(15000000)  # >50 independent TS ticks
        return self.call('_video_fifo_begin')


class Tests(unittest.TestCase):
    test_fixed_mode2_all_lengths_preserve_irq_state = prior.Tests.test_fixed_mode2_all_lengths_preserve_irq_state
    test_first_correct_2_through_5_continues_without_reset = prior.Tests.test_first_correct_2_through_5_continues_without_reset

    def test_identity(self):
        b=Board().ready()
        self.assertIn(b'audio-direct-mode2-loop-v1', b.uart)
        line=b.remote(1,'P')[1]
        self.assertIn(b'rattempt=0000 rdone=0000 rloop=01', line)
        self.assertIn(b'ok=00', b.remote(2,'2')[1])

    def test_twenty_separate_repairs_no_limit_and_stack_canary(self):
        b=Board().ready(); b.cpu.set_memory_block(0x3C00, bytes([0xA7])*256)
        b.mem[0x1234]=0x96
        for n in range(1,21):
            old=b.load(base.WP,2); b.fault()
            self.assertEqual(b.load(base.WP,2),old)
            self.assertEqual(b.value('_spi_guard',1),3)
            self.assertEqual(b.begin(),1)
            self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)
            self.assertEqual(b.value('_video_fifo_done'),n)
            self.assertEqual(b.value('_video_fifo_attempts'),n)
            self.assertEqual(b.value('_spi_guard',1),0)
        self.assertNotIn(0x82,b.controls)
        self.assertNotIn(b'AV:DIAG-STOP',b.uart)
        self.assertEqual(b.mem[0x1234],0x96)
        self.assertEqual(bytes(b.cpu.memory[0x3C00:0x3D00]),bytes([0xA7])*256)
        self.assertGreaterEqual(b.min_sp,0x3D00)
        self.assertEqual(b.cover(),0) # direct JPEG handoff still works after repeated repairs

    def test_backoff_uart_and_no_spi_during_wait(self):
        b=Board().ready(); b.fault(); before=b.spi_ops,len(b.writes)
        for _ in range(10): self.assertEqual(b.call('_video_fifo_begin'),0)
        self.assertEqual((b.spi_ops,len(b.writes)),before)
        self.assertIn(b'lock=03',b.remote(3,'P')[1])
        self.assertIn(b'ok=00',b.remote(4,'J')[1])
        self.assertIn(b'ok=01',b.remote(5,'S')[1])
        self.assertEqual(b.begin(),0) # explicit human pause is respected
        self.assertIn(b'ok=01',b.remote(6,'R')[1])
        self.assertEqual(b.begin(),1)

    def test_backoff_wrap_and_dead_irq_fallback(self):
        b=Board().ready(); b.elapsed=65530*286720; b.advance(0); b.fault()
        self.assertEqual(b.begin(),1) # unsigned tick subtraction crosses FFFF
        b=Board().ready(); b.fault(); b.tick_running=False
        # Exercise the final two polls of the compiled fallback, not 65535 slow Python calls.
        b.cpu.set_memory_block(local_addr('_fifo_wait_tick'),b.value('_ticks').to_bytes(2,'little'))
        b.cpu.set_memory_block(local_addr('_fifo_wait_budget'),(2).to_bytes(2,'little'))
        self.assertEqual(b.call('_video_fifo_begin'),0)
        self.assertEqual(b.call('_video_fifo_begin'),1)

    def test_failed_reset_retries_later_not_infinite_call(self):
        b=Board().ready(); b.fault(); b.drop_reset_assert=True
        for _ in range(3):
            before=len(b.writes)
            self.assertEqual(b.begin(),0)
            self.assertEqual(b.value('_spi_guard',1),3)
            self.assertEqual([a for a,v in b.writes[before:]],[base.CPU])
        self.assertEqual(b.value('_video_fifo_done'),0)
        self.assertEqual(b.value('_video_fifo_attempts'),3)
        b.drop_reset_assert=False
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_pointer_reset_failure_cpu_left_asserted_can_recover(self):
        b=Board().ready(); b.fault(); b.inject='wp'
        self.assertEqual(b.begin(),0)
        self.assertEqual(b.load(base.CPU),1)
        self.assertEqual(b.value('_spi_guard',1),3)
        b.inject=None
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_bad_redraw_is_quarantined_then_fresh_frame(self):
        b=Board().ready(); b.fault(); self.assertEqual(b.begin(),1)
        b.fault()
        self.assertEqual(b.call('_video_fifo_finish',1),0)
        self.assertEqual(b.value('_video_fifo_done'),0)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertEqual(b.begin(),1)
        before=len(b.writes); b.call('_ft_flush')
        self.assertEqual(len(b.writes),before) # no old tail replay
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_bad_completion_never_claims_success_and_can_retry(self):
        for failure in ('empty','marker','swap','raster'):
            b=Board().ready(); b.fault(); b.begin(); drawn=b.fresh_frame()
            if failure=='empty': b.store(base.CMD_DL,0,2)
            if failure=='marker': b.marker_drop=True
            if failure=='swap': b.swap_stuck=True; b.store(base.DLSWAP,2)
            if failure=='raster': b.frame_running=False
            self.assertEqual(b.call('_video_fifo_finish',drawn),0)
            self.assertEqual(b.value('_video_fifo_done'),0)
            self.assertEqual(b.value('_spi_guard',1),3)
            b.marker_drop=b.swap_stuck=False; b.frame_running=True
            self.assertEqual(b.begin(),1)
            self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_unresponsive_ft_no_reset_writes_then_returns(self):
        b=Board().ready(); b.fault(); b.respond=False; before=len(b.writes)
        for _ in range(3): self.assertEqual(b.begin(),0)
        self.assertEqual(len(b.writes),before)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertIn(b'lock=03',b.remote(4,'P')[1])
        b.respond=True
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_non_fifo_watchdog_fault_enters_loop(self):
        b=Board().ready(); b.store(base.PCLK,0)
        self.assertEqual(b.call('_video_restore',2),0)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertEqual(b.begin(),0) # FIFO reset cannot fix missing pixel clock; keep trying
        b.store(base.PCLK,2)
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)

    def test_lost_handoff_and_startup_never_reclaimed(self):
        for guard in (1,2):
            b=Board().ready(); b.fault()
            b.cpu.memory[base.SYMS['_spi_guard']]=guard
            before=b.spi_ops,len(b.writes),len(b.controls)
            self.assertEqual(b.begin(),0)
            self.assertEqual((b.spi_ops,len(b.writes),len(b.controls)),before)
        b=Board().boot(); b.fault()
        self.assertEqual(b.value('_spi_guard',1),2)
        self.assertEqual(b.value('_video_fifo_attempts'),0)

    def test_counter_wrap_does_not_reintroduce_limit(self):
        b=Board().ready()
        for name in ('_video_fifo_attempts','_video_fifo_done'):
            b.cpu.set_memory_block(base.SYMS[name],bytes([255,255]))
        b.fault(); self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)
        self.assertEqual(b.value('_video_fifo_attempts'),0)
        self.assertEqual(b.value('_video_fifo_done'),0)
        b.fault(); self.assertEqual(b.begin(),1)

    def test_ring_wrap_and_postpublication_failure(self):
        b=Board().ready()
        for size in (1024,1024,1024,1008): b.queue(bytes(size)); b.call('_ft_flush')
        b.queue(bytes(range(64))); b.inject,b.target='byte',base.RAM_CMD+8
        b.call('_ft_flush'); b.inject=None
        self.assertEqual(b.load(base.WP,2),4080)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)
        b=Board().ready(); b.queue(bytes(16)); b.inject='wp'; b.call('_ft_flush')
        self.assertIn(b'AV:Q kind=02 addr=3020FC',b.uart)
        self.assertEqual(b.load(base.WP,2),20) # already published, not called prevented
        b.inject=None
        self.assertEqual(b.begin(),1)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)


if __name__=='__main__': unittest.main(verbosity=2)
