"""Actual linked Z80 client with deterministic ESP command/result interleavings."""
import os
from pathlib import Path
import unittest
os.environ.setdefault('AUDIUS_DIAG_BUILD', str(Path(__file__).resolve().parents[1]/'build/release'))
from test_bus_fence import Board, base

class HttpBoard(Board):
    def __init__(self, modern=True):
        super().__init__()
        self.modern=modern
        self.commands=[]
        self.reply=1
        self.handle=0
        self.error=0xB2
        self.poll_fail=False

    def output(self, port, value):
        tx=bytes(self.tx) if port & 255 == 0x77 and self.ctrl==0x13 and value!=0x13 else b''
        super().output(port,value)
        if tx[:2]==b'\x01\x00' and len(tx)>=4:
            cmd=tx[3]; self.commands.append(cmd); self.esp[1]=1
            if cmd==0x33: self.esp[1]=1 if self.modern else 0x80; self.esp[2]=1
            elif cmd==0x18: self.esp[1]=3
            elif cmd==0x20: self.esp[1]=2
            elif cmd==0x31:
                self.esp[2]=self.reply
                self.esp[3:7]=(25949).to_bytes(4,'little')
                self.esp[11]=self.handle;self.esp[12]=self.error
                if self.poll_fail: self.esp[1]=0x80
            elif cmd==0x9B: self.esp[16:36]=bytes(range(20))
        elif tx[:1]==b'\x07': self.esp[1]=1

    def detect(self):
        self.assert_call('_zf_detect',b'\x00\xc1',1)
        return self

    def assert_call(self,name,args,result):
        actual=self.call(name,args=args)
        assert actual==result,(name,actual,result)

    def start(self):
        self.cpu.set_memory_block(0xc000,b'https://example.test/x\0')
        self.assert_call('_zf_get_start',b'\x00\xc0',0)

    def poll(self):
        return self.call('_zf_get_poll',args=b'\x00\xc2\x04\xc2')

class Tests(unittest.TestCase):
    def test_spectrum_and_controls_during_get(self):
        b=HttpBoard().detect();b.start()
        self.assertIn(0x30,b.commands);self.assertNotIn(0x20,b.commands)
        self.assertEqual(b.call('_zf_busy'),0)
        for _ in range(50):
            self.assertEqual(b.poll(),3)
            b.assert_call('_zf_audio_vis',b'\x00\xc3',0)
            self.assertEqual(bytes(b.cpu.memory[0xc300:0xc314]),bytes(range(20)))
            b.assert_call('_zf_audio_volume',b'\x08',0)
        b.reply=2;self.assertEqual(b.poll(),0)
        self.assertEqual(b.cpu.memory[0xc200],0)
        self.assertEqual(int.from_bytes(b.cpu.memory[0xc204:0xc208],'little'),25949)

    def test_completion_and_error_not_hidden_by_spectrum(self):
        for reply,expected in ((2,0),(3,1)):
            b=HttpBoard().detect();b.start();b.reply=reply;b.handle=255
            b.assert_call('_zf_audio_vis',b'\x00\xc3',0)
            self.assertEqual(b.poll(),expected)
            if reply==2:self.assertEqual(b.cpu.memory[0xc200],255)
            else:self.assertEqual(b.call('_zf_last_status'),0xB2)

    def test_second_start_does_not_replace_active_job(self):
        b=HttpBoard().detect();b.start();n=len(b.commands)
        b.assert_call('_zf_get_start',b'\x00\xc0',3)
        self.assertEqual(len(b.commands),n)

    def test_timeout_cancels(self):
        b=HttpBoard().detect();b.start()
        a=base.SYMS['_ticks']
        b.cpu.memory[a:a+2]=(6500).to_bytes(2,'little')
        self.assertEqual(b.poll(),2);self.assertIn(0x32,b.commands)

    def test_error_code_ready_is_not_ok(self):
        b=HttpBoard().detect();b.start();b.reply=3;b.error=1
        self.assertEqual(b.poll(),1)
        self.assertEqual(b.call('_zf_busy'),0)

    def test_poll_failure_cancels(self):
        b=HttpBoard().detect();b.start();b.poll_fail=True
        self.assertEqual(b.poll(),1);self.assertIn(0x32,b.commands)
        b.poll_fail=False;b.start()

    def test_legacy_fallback(self):
        b=HttpBoard(False).detect();b.start()
        self.assertIn(0x20,b.commands);self.assertNotIn(0x30,b.commands)
        self.assertEqual(b.call('_zf_busy'),1)
        b.esp[1]=1;b.esp[11]=7;b.esp[3:7]=(12).to_bytes(4,'little')
        self.assertEqual(b.poll(),0);self.assertEqual(b.cpu.memory[0xc200],7)

if __name__=='__main__':unittest.main(verbosity=2)
