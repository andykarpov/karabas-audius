"""Native Windows SDCC build, isolated output; no SD or ESP writes."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from mkspg import build


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--mode', choices=('release', 'diag', 'fullft', 'normal'), default='diag')
    ap.add_argument('--sdcc-bin', type=Path, default=os.environ.get('SDCC_BIN'), help='SDCC 4.2.0 bin directory; otherwise PATH')
    ap.add_argument('--esp-bin', type=Path, default=os.environ.get('ESP_TC'), help='Xtensa ESP GCC bin directory; otherwise PATH')
    ap.add_argument('--elf', type=Path, help='a built AUDIUS.ELF (res/AUDIUS.ELF) instead of building it')
    ap.add_argument('--out', type=Path, help='Separate output; keep the installed evidence build intact')
    ap.add_argument('--fifo-verify', action='store_true', help='Diagnostic readback before publishing FIFO')
    ap.add_argument('--fpga-only', action='store_true', help='No ESP ELF or direct FT handoff; requires FIFO verification')
    ap.add_argument('--read-ab', action='store_true', help='UART-selected read variants, unchanged SCK; requires --fpga-only')
    ap.add_argument('--fifo-read5', action='store_true', help='Mixed ESP direct JPEG: stop only after five consecutive FIFO read mismatches')
    ap.add_argument('--fifo-repair2', action='store_true', help='READ5 plus fixed IRQ-masked reads and one FIFO reset/full-redraw attempt')
    ap.add_argument('--fifo-loop', action='store_true', help='Unlimited bounded FIFO recovery attempts with backoff; requires --fifo-repair2')
    args = ap.parse_args()
    if args.mode == 'release':
        if args.fpga_only or args.read_ab: ap.error('Release uses the mixed ESP/FT path and fixed read mode 2')
        args.fifo_verify = args.fifo_read5 = args.fifo_repair2 = args.fifo_loop = True
    if args.fifo_verify and args.mode not in ('diag', 'release'): ap.error('--fifo-verify requires --mode diag or release')
    if args.fpga_only and not args.fifo_verify: ap.error('--fpga-only requires --fifo-verify')
    if args.read_ab and not args.fpga_only: ap.error('--read-ab requires --fpga-only')
    if args.fifo_read5 and (not args.fifo_verify or args.fpga_only):
        ap.error('--fifo-read5 requires --fifo-verify and the mixed direct ESP path (no --fpga-only)')
    if args.fifo_repair2 and not args.fifo_read5:
        ap.error('--fifo-repair2 requires --fifo-read5')
    if args.fifo_loop and not args.fifo_repair2:
        ap.error('--fifo-loop requires --fifo-repair2')
    out = args.out.resolve() if args.out else ROOT / ('build/release' if args.mode == 'release' else 'build/bus-' + args.mode)
    out.mkdir(parents=True, exist_ok=True)
    # AUDIO_BUS_DIAG also selects the proven ownership/failure policy. Do not
    # remove it from release: AUDIO_RELEASE removes I/O, not the safety policy.
    flags = {'release': ['-DAUDIO_BUS_DIAG', '-DAUDIO_RELEASE'], 'diag': ['-DAUDIO_BUS_DIAG'],
             'fullft': ['-DTEST_JSON', '-DFULL_FT_TEST'], 'normal': []}[args.mode]
    if args.fifo_verify: flags += ['-DFT_FIFO_VERIFY']
    if args.fpga_only: flags += ['-DAUDIO_FPGA_ONLY']
    if args.read_ab: flags += ['-DFT_READ_AB']
    if args.fifo_read5: flags += ['-DFT_FIFO_READ5']
    if args.fifo_repair2: flags += ['-DFT_FIFO_REPAIR']
    if args.fifo_loop: flags += ['-DFT_FIFO_LOOP']
    def run(*cmd):
        subprocess.run(list(map(str, cmd)), cwd=ROOT, check=True)
    def compiler(name):
        executable = name + ('.exe' if os.name == 'nt' else '')
        path = str(args.sdcc_bin / executable) if args.sdcc_bin else shutil.which(executable)
        if not path or not Path(path).is_file(): ap.error(f'{name} not found; set --sdcc-bin or SDCC_BIN')
        return path
    sdcc, sdas = compiler('sdcc'), compiler('sdasz80')
    from build_elf import build_elf
    elf = args.elf.resolve() if args.elf else build_elf(out/'esp-asset', args.esp_bin)
    objs = []
    for name in ('crt0', 'jsrun') + (('readspi',) if args.read_ab else ()):
        obj = out / (name + '.rel')
        run(sdas, '-plosgff', '-o', obj, ROOT/'src'/ (name+'.s'))
        objs.append(obj)
    groups = ('main ft fmt store', 'kbd kbd_hw ui font cp seek vis dlcache',
              'zifi32 net json audius hosts', 'sd config ini video fatfs/ff')
    for bank, names in enumerate(groups):
        for name in names.split():
            src = ROOT/'src'/(name+'.c')
            obj = out/(name+'.rel')
            obj.parent.mkdir(parents=True, exist_ok=True)
            if name == 'ui':
                src = out/'ui.cp.c'
                run(sys.executable, ROOT/'tools/cpsrc.py', ROOT/'src/ui.c', src)
            bankflags = ['--codeseg', f'BANK{bank}', '--constseg', f'BANK{bank}'] if bank else []
            run(sdcc, '-mz80', '--std-sdcc11', '--opt-code-size', '-I'+str(ROOT/'src'),
                '-DAPP_VERSION="'+(ROOT/'VERSION').read_text().strip()+'"', *flags, *bankflags,
                *(['--opt-code-speed'] if name in ('json', 'audius') else []), '-c', src, '-o', obj)
            objs.append(obj)
    run(sdcc, '-mz80', '--no-std-crt0', '--code-loc', '0x0100', '--data-loc', '0x2000',
        '-Wl-b_BANK1=0x14000', '-Wl-b_BANK2=0x24000', '-Wl-b_BANK3=0x34000', *objs, '-o', out/'audius.ihx')
    run(sys.executable, ROOT/'tools/ihxsplit.py', out/'audius.ihx', out/'audius.map', out/'pages')
    for page, file in (('50', elf), ('80', 'res/font16.bin'),
                       ('84', 'res/font20.bin'), ('89', 'res/font28.bin'), ('a1', 'res/font14.bin')):
        run(sys.executable, ROOT/'tools/mkpages.py', out/'res', page, ROOT/file)
    sources = [out/'pages', out/'res']
    if args.mode == 'fullft':
        # Existing deterministic JSON/JPEG fixtures, not a live network test.
        sources += [ROOT/'build/fullft/json']
        for name in ('page70.bin', 'page72.bin'):
            shutil.copy2(ROOT/'build/fullft/res'/name, out/'res'/name)
    blocks = [(int(p.stem[4:], 16), p.read_bytes()) for d in sources for p in sorted(d.glob('page*.bin'))]
    assert len({pg for pg, _ in blocks}) == len(blocks), 'Overlapping SPG resource pages'
    desc = 'Audius release ' + (ROOT/'VERSION').read_text().strip() if args.mode == 'release' else 'Audius bus ' + args.mode
    spg = build(blocks, 0xC000, 0xBFFE, 0x20, desc)
    (out/('karabas_audius.spg' if args.mode == 'release' else 'audius.spg')).write_bytes(spg)
    if args.mode == 'diag':
        (out/('AV_ESP2.SPG' if args.fifo_repair2 else 'AV_ESP5.SPG' if args.fifo_read5 else 'AV_READ.SPG' if args.read_ab else 'AV_FPGA.SPG' if args.fpga_only else 'AV_VERIFY.SPG' if args.fifo_verify else 'AV_DIAG.SPG')).write_bytes(spg)
    result = {'mode': args.mode, 'fifo_verify': args.fifo_verify, 'fpga_only': args.fpga_only, 'read_ab': args.read_ab, 'bytes': len(spg), 'sha256': hashlib.sha256(spg).hexdigest(),
              'fifo_reads': 5 if args.fifo_read5 else 2 if args.fifo_verify else 0,
              'fifo_retry_until_match': args.fifo_read5,
              'fifo_repair_limit': None if args.fifo_loop else 1 if args.fifo_repair2 else 0,
              'fifo_repair_repeat': args.fifo_loop,
              'fifo_repair_retry_delay_ticks': 50 if args.fifo_loop else 0,
              'fixed_read_mode': 2 if args.fifo_repair2 else None,
              'version': (ROOT/'VERSION').read_text().strip(), 'diagnostic_uart': args.mode != 'release',
              'elf_sha256': hashlib.sha256(elf.read_bytes()).hexdigest()}
    (out/'manifest.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
