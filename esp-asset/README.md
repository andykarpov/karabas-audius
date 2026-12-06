# Audius ESP32-S3 cover ELF

`asset.c` is the complete module source. `tjpgd_rom.h` describes the JPEG API in
ESP32-S3 ROM; `module.ld` binds its entry points. This is S3-specific, not a
portable binary for arbitrary ESP chips. The main firmware does not gain a
separate Audius JPEG decoder.

`elf_services.h` is a vendored snapshot of the paired firmware's append-only
ABI (magic 0x31565345, version 1). Do not reorder existing members. The module
checks the table size and `ft_ramg_write` callback before accessing the tail.

From the Audius repository root:

```sh
python tools/build_elf.py --esp-bin /path/to/xtensa/bin
```

Toolchain: Xtensa GCC 14.2.0; output `build/esp-asset/AUDIUS.ELF`. The normal
`tools/build.py` builds its own copy and embeds it in the SPG automatically.
No ESP-IDF checkout or sibling firmware directory is required.

Operation 1 accepts a bounded JPEG buffer and requires a 480x480 image.
Invalid/truncated/unsupported data returns an error before requesting the bus.
The ROM decoder converts into the module's 460800-byte RGB565 buffer in PSRAM;
the callback writes only cover RAM_G, never RAM_CMD or video registers.
There is a further 4096-byte work area; text is about 812 bytes with the pinned
toolchain. The ELF file itself is 1476 bytes for this revision.

ZX loads the embedded module through the existing object/LOAD_ELF protocol.
ELF execution requests the late generation-tagged F2 grant; only ZX tri-states
the FPGA SPI drivers. The firmware performs dual-SPI ~26.67 MHz transfer,
restores single-SPI/slave mode and acknowledges completion. DOOM and Audius
modules are not intended to execute simultaneously; their SPI settings remain
transaction-scoped. S3 ROM code is not redistributed in this repository.
