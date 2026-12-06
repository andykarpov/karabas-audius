"""Build the self-contained ESP32-S3 cover module; requires Xtensa GCC 14.2."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def build_elf(out, toolchain=None):
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    def tool(suffix):
        # Both ESP-IDF and older standalone toolchains provide these aliases.
        for prefix in ('xtensa-esp32s3-elf-', 'xtensa-esp-elf-'):
            name = prefix + suffix + ('.exe' if os.name == 'nt' else '')
            path = str(Path(toolchain)/name) if toolchain else shutil.which(name)
            if path and Path(path).is_file():
                return path
        raise SystemExit('Xtensa toolchain not found; set --esp-bin or ESP_TC')
    def run(*args):
        subprocess.run(list(map(str, args)), cwd=ROOT, check=True)
    src, obj, elf = ROOT/'esp-asset', out/'asset.o', out/'AUDIUS.ELF'
    # another GCC builds another module (15.2: 96 bytes more code); only the one of 14.2.0 is tested
    version = subprocess.run([tool('gcc'), '-dumpversion'], capture_output=True, text=True,
                             check=True).stdout.strip()
    if version != '14.2.0':
        raise SystemExit(f'Xtensa GCC {version}: 14.2.0 wanted (--esp-bin or ESP_TC)')
    run(tool('gcc'), '-std=gnu11', '-fPIC', '-Os', '-ffunction-sections', '-fdata-sections',
        '-fno-builtin', '-I'+str(src), '-c', src/'asset.c', '-o', obj)
    run(tool('gcc'), '-nostdlib', '-fPIE', '-pie', '-Wl,--gc-sections', '-Wl,-T,'+str(src/'module.ld'),
        obj, '-Wl,--start-group', '-lc', '-lgcc', '-Wl,--end-group', '-o', elf)
    run(tool('strip'), '-R', '.hash', '-R', '.dynsym', '-R', '.dynstr', '-R', '.got.loc',
        '-R', '.dynamic', '-R', '.got', elf)
    run(tool('size'), elf)
    return elf


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=ROOT/'build/esp-asset')
    parser.add_argument('--esp-bin', type=Path, default=os.environ.get('ESP_TC'))
    args = parser.parse_args()
    build_elf(args.out, args.esp_bin)
