"""Actual linked Z80 mode2/one-shot FIFO recovery; digital model, no COM/SD.

The model executes marker/swap but is not a full renderer. Positive finish tests
supply CMD_DL length explicitly; physical pixels and signal timing are untested.
"""
import os
from pathlib import Path
import unittest

os.environ.setdefault('AUDIUS_DIAG_BUILD', str(Path(__file__).resolve().parents[1]/'build/direct-repair2'))
import test_fifo_verify as fifo
import test_video_watchdog as base


class Board(fifo.Board):
    def __init__(self):
        super().__init__()
        self.bad_reads = 0
        self.samples = []
        self.sample = None
        self.irq_trace = []
        self.trace_reads = False
        self.drop_reset_assert = False
        self.min_sp = 65535

    def consume_commands(self):
        if not self.load(base.CPU):
            super().consume_commands()

    def output(self, port, value):
        self.min_sp = min(self.min_sp, self.cpu.sp)
        if self.trace_reads and port & 255 in (0x57,0x77):
            self.irq_trace.append(('out',port&255,value,int(self.cpu._Z80State__iff1[0])))
        if port & 255 == 0x77:
            self.sample = None
        if (self.drop_reset_assert and port & 255 == 0x57 and self.ctrl == 7
                and len(self.tx) >= 3 and self.tx[0] & 0x80
                and self.ptr == base.CPU and value == 1):
            value = 0
        super().output(port,value)
        if (port & 255 == 0x57 and self.ctrl == 7 and len(self.tx) == 3
                and not self.tx[0] & 0x80 and self.ptr == base.RAM_CMD):
            self.sample = dict(writes=len(self.writes), uart=len(self.uart), data=bytearray())
            self.samples.append(self.sample)

    def input(self, port):
        self.min_sp = min(self.min_sp, self.cpu.sp)
        address = self.ptr-1
        value = super().input(port)
        if port & 255 == 0x57 and self.sample is not None and address >= base.RAM_CMD:
            if address == base.RAM_CMD and self.bad_reads:
                value ^= 1
                self.bad_reads -= 1
            self.sample['data'].append(value)
        if self.trace_reads and port & 255 in (0x57,0x77):
            self.irq_trace.append(('in',port&255,value,int(self.cpu._Z80State__iff1[0])))
        return value

    def ready(self):
        self.boot()
        self.cpu.memory[base.SYMS['_video_fifo_ready']] = 1
        return self

    def fail5(self):
        self.queue(bytes(range(32)))
        self.bad_reads = 5
        self.call('_ft_flush')

    def fresh_frame(self):
        self.call('_dlc_reset')
        self.call('_dlc_frame_begin')
        self.queue(bytes.fromhex('00FFFFFF0000000207000026'))
        drawn = self.call('_dlc_frame_end')
        self.store(base.CMD_DL,16,2) # minimal model does not render display lists
        return drawn


class Tests(unittest.TestCase):
    def test_identity_and_no_switchable_mode(self):
        b=Board().ready()
        self.assertIn(b'audio-direct-mode2-repair1-v1',b.uart)
        self.assertIn(b'repair=01 rmode=02 rstate=00 rattempt=00 rdone=00',b.remote(1,'P')[1])
        self.assertIn(b'ok=00',b.remote(2,'2')[1])
        self.assertEqual(b.cover(),0)
        self.assertEqual(b.grants,[17])

    def test_first_correct_2_through_5_continues_without_reset(self):
        for bad in range(1,5):
            b=Board().ready(); before=len(b.writes)
            b.queue(bytes(range(32))); b.bad_reads=bad; b.call('_ft_flush')
            self.assertEqual(len(b.samples),bad+1)
            self.assertEqual(b.load(base.WP,2),32)
            self.assertEqual(b.value('_spi_guard',1),0)
            self.assertEqual(b.value('_ft_retry_streak',1),0)
            self.assertEqual(b.value('_ft_retry_recovered'),1)
            self.assertFalse(any(a==base.CPU for a,v in b.writes[before:]))

    def test_five_reads_quarantine_before_publish_no_interleaved_writes_or_uart(self):
        b=Board().ready(); b.call('_dlc_frame_begin'); b.fail5()
        self.assertEqual(len(b.samples),5)
        self.assertEqual(len({s['writes'] for s in b.samples}),1)
        self.assertEqual(len({s['uart'] for s in b.samples}),1)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertEqual(b.value('_video_fifo_state',1),1)
        self.assertEqual(b.load(base.WP,2),0)
        self.assertNotIn(0x82,b.controls)
        before=b.spi_ops,len(b.writes)
        self.assertEqual(b.call('_dlc_frame_end'),0)
        b.cover(); b.call('_ft_init'); b.queue(bytes(32)); b.call('_ft_flush')
        self.assertEqual((b.spi_ops,len(b.writes)),before)

    def test_verified_reset_and_full_frame_confirmation(self):
        b=Board().ready()
        b.cpu.set_memory_block(0x3C00,bytes([0xA7])*256)
        b.fail5(); before=len(b.writes)
        b.mem[0x1234]=0xA7
        self.assertEqual(b.call('_video_fifo_begin'),1)
        self.assertEqual(b.value('_video_fifo_state',1),2)
        self.assertEqual(b.value('_spi_guard',1),0)
        self.assertEqual((b.load(base.RP,2),b.load(base.WP,2),b.load(base.CPU)),(0,0,0))
        self.assertTrue(all(a in {base.CPU,base.RP,base.RP+1,base.WP,base.WP+1,
                                 base.CMD_DL,base.CMD_DL+1} for a,v in b.writes[before:]))
        self.assertEqual(b.mem[0x1234],0xA7)
        self.assertEqual(b.call('_video_fifo_finish',b.fresh_frame()),1)
        self.assertEqual(b.value('_video_fifo_state',1),0)
        self.assertEqual(b.value('_video_fifo_done',1),1)
        self.assertIn(b'AV:REC-OK full-ui',b.uart)
        self.assertEqual(b.cover(),0)
        self.assertEqual(bytes(b.cpu.memory[0x3C00:0x3D00]),bytes([0xA7])*256)
        self.assertGreaterEqual(b.min_sp,0x3D00)

    def test_partial_frame_is_not_swapped_and_old_tail_not_replayed(self):
        b=Board().ready(); b.call('_dlc_frame_begin'); b.fail5()
        b.queue(bytes.fromhex('01FFFFFF')) # remainder of the discarded frame
        self.assertEqual(b.call('_dlc_frame_end'),0)
        self.assertEqual(b.call('_video_fifo_begin'),1)
        before=len(b.writes)
        b.call('_ft_flush')
        self.assertEqual(len(b.writes),before)
        self.assertEqual(b.load(base.WP,2),0)

    def test_corrupted_publication_is_reset_but_not_called_unpublished(self):
        b=Board().ready(); b.queue(bytes(16)); b.inject='wp'; b.call('_ft_flush')
        self.assertIn(b'AV:Q kind=02 addr=3020FC',b.uart)
        self.assertEqual(b.load(base.WP,2),20)
        self.assertEqual(b.value('_spi_guard',1),3)
        b.inject=None
        self.assertEqual(b.call('_video_fifo_begin'),1)
        self.assertEqual(b.load(base.WP,2),0)

    def test_ring_wrap_failure_aborts_both_fragments(self):
        b=Board().ready()
        for size in (1024,1024,1024,1008): b.queue(bytes(size)); b.call('_ft_flush')
        b.queue(bytes(range(64))); b.bad_reads=5; b.call('_ft_flush')
        self.assertEqual(b.load(base.WP,2),4080)
        self.assertEqual(b.value('_spi_guard',1),3)
        self.assertEqual(b.call('_video_fifo_begin'),1)
        self.assertEqual(b.load(base.WP,2),0)

    def test_second_persistent_fault_stops_no_second_reset(self):
        b=Board().ready(); b.fail5(); b.call('_video_fifo_begin')
        b.call('_video_fifo_finish',b.fresh_frame())
        before=len(b.writes)
        b.inject,b.target='byte',base.RAM_CMD+b.load(base.WP,2)
        b.queue(bytes(32)); b.call('_ft_flush')
        self.assertEqual(b.value('_spi_guard',1),2)
        self.assertEqual(b.value('_video_fifo_attempts',1),1)
        self.assertFalse(any(a==base.CPU for a,v in b.writes[before:]))

    def test_fault_during_redraw_stops(self):
        b=Board().ready(); b.fail5(); b.call('_video_fifo_begin')
        b.fail5()
        self.assertEqual(b.value('_spi_guard',1),2)
        self.assertEqual(b.call('_video_fifo_finish',1),0)

    def test_startup_fault_does_not_skip_esp_initialization(self):
        b=Board().boot(); b.fail5()
        self.assertEqual(b.value('_spi_guard',1),2)
        self.assertEqual(b.value('_video_fifo_attempts',1),0)

    def test_reset_assertion_must_be_verified_before_pointer_writes(self):
        b=Board().ready(); b.fail5(); b.drop_reset_assert=True; before=len(b.writes)
        self.assertEqual(b.call('_video_fifo_begin'),0)
        self.assertEqual(b.value('_spi_guard',1),2)
        self.assertEqual([a for a,v in b.writes[before:]],[base.CPU])

    def test_reset_pointer_corruption_stops_without_release(self):
        b=Board().ready(); b.fail5(); b.inject='wp'
        self.assertEqual(b.call('_video_fifo_begin'),0)
        self.assertEqual(b.load(base.CPU),1)
        self.assertEqual(b.value('_spi_guard',1),2)

    def test_never_reclaims_esp_or_sticky_stop(self):
        for guard in (1,2):
            b=Board().ready()
            b.cpu.memory[base.SYMS['_video_fifo_state']]=1
            b.cpu.memory[base.SYMS['_spi_guard']]=guard
            before=b.spi_ops,len(b.writes),len(b.controls)
            self.assertEqual(b.call('_video_fifo_begin'),0)
            self.assertEqual((b.spi_ops,len(b.writes),len(b.controls)),before)
            self.assertEqual(b.value('_spi_guard',1),guard)

    def test_invalid_display_list_or_missing_marker_cannot_confirm(self):
        for kind in ('empty','marker','swap'):
            b=Board().ready(); b.fail5(); b.call('_video_fifo_begin')
            drawn=b.fresh_frame()
            if kind=='empty': b.store(base.CMD_DL,0,2)
            if kind=='marker': b.marker_drop=True
            if kind=='swap': b.swap_stuck=True; b.store(base.DLSWAP,2)
            self.assertEqual(b.call('_video_fifo_finish',drawn),0)
            self.assertEqual(b.value('_spi_guard',1),2)
            self.assertEqual(b.value('_video_fifo_done',1),0)

    def test_fixed_mode2_all_lengths_preserve_irq_state(self):
        for enabled in (0,1):
            for size in (0,1,4,15,16,17,31,32,257):
                b=Board(); c=b.cpu; address=0xF0000; dest=0x3C20
                data=bytes((i*37+0x96)&255 for i in range(size))
                for i,v in enumerate(data): b.mem[address+i]=v
                c._Z80State__iff1[0]=c._Z80State__iff2[0]=enabled
                c._Z80State__int_disabled[0]=0
                # IRQ_ON of ts.h: EI only once IRQ_START ran (irq_on), never by LD A,I
                c.set_memory_block(base.SYMS['_irq_on'],bytes([enabled]))
                c.set_memory_block(dest-1,bytes([0xA5])*(size+2))
                c.pc=base.SYMS['_ft_rdmem']; c.sp=0x3F00
                c.set_memory_block(c.sp,base.STOP.to_bytes(2,'little')+
                                   dest.to_bytes(2,'little')+size.to_bytes(2,'little'))
                c.de,c.hl=address&65535,address>>16
                b.trace_reads=True; c.set_breakpoint(base.STOP); c.ticks_to_stop=1000000
                event=c.run(); c.clear_breakpoint(base.STOP); b.trace_reads=False
                self.assertTrue(event&2)
                self.assertEqual(bytes(c.memory[dest:dest+size]),data)
                self.assertEqual(c.memory[dest-1],0xA5); self.assertEqual(c.memory[dest+size],0xA5)
                self.assertEqual(int(c._Z80State__iff1[0]),enabled)
                self.assertEqual(int(c._Z80State__iff2[0]),enabled)
                self.assertTrue(all(t[3]==0 for t in b.irq_trace))
                cs=[t for t in b.irq_trace if t[:2]==('out',0x77)]
                self.assertEqual(len(cs),2*((size+15)//16))


if __name__=='__main__': unittest.main(verbosity=2)
