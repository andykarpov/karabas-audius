#pragma once
#include <stdint.h>
/* RUN_FUNC3_API (D6) supplies this as the sixth argument. D5 stays unchanged.
 * Firmware-owned callback: valid only during the synchronous ELF invocation.
 * set_paused is an absolute mask; zero resumes only services paused by this ELF.
 * No arbitrary FreeRTOS handles, task deletion, or persistent NVS changes. */
enum {
  ELF_SERVICE_AT_CMD = 1, ELF_SERVICE_AT_RX = 2,
  ELF_SERVICE_WIFI_RECONNECT = 4, ELF_SERVICE_WIFI_AUTO = 8,
  ELF_SERVICE_CONSOLE = 16, ELF_SERVICE_WIFI_RADIO = 32,
  ELF_SERVICE_MOUSE = 64, ELF_SERVICE_DOOM = 127
};
#define ELF_SERVICES_MAGIC 0x31565345u
/* Optional profiling events. Only records wall-clock timestamps/counters;
 * never prints, changes scheduling or touches the SPI bus from this callback. */
enum {
  ELF_PROF_OTHER, ELF_PROF_TICKS, ELF_PROF_AUDIO, ELF_PROF_RENDER,
  ELF_PROF_FT, ELF_PROF_HANDOFF, ELF_PROF_PHASES,
  ELF_PROF_RESET = 0x100, ELF_PROF_BEGIN, ELF_PROF_END
};
/* Detail markers partition only selected render work; they are INCLUDED in
 * render/planes/masked, not additional frame time. No ABI layout change. */
enum {
  ELF_PROF_RENDER_DETAIL = 0x201,
  ELF_DETAIL_FLATS = 0, ELF_DETAIL_SKY, ELF_DETAIL_SORT,
  ELF_DETAIL_SPRITES, ELF_DETAIL_MIDWALL, ELF_DETAIL_WEAPON,
  ELF_DETAIL_OFF
};
enum { ELF_SKY_COLUMNS = 8 };
typedef struct ElfSkyStrip {
  uint8_t *frame; /* Writable 512x320 row-major frame; not retained. */
  const uint8_t *colormap;
  const uint8_t *source[ELF_SKY_COLUMNS]; /* 128 texels per non-empty column. */
  int32_t x, count, center, texturemid, iscale;
  int32_t top[ELF_SKY_COLUMNS], bottom[ELF_SKY_COLUMNS]; /* Inclusive; top>bottom means empty. */
} ElfSkyStrip;
typedef struct ElfServices {
  uint32_t magic, version, bytes, supported;
  int (*set_paused)(uint32_t mask);
  uint32_t (*get_paused)(void);
  /* Optional append-only v1 extension. Synchronous, never retains data from
   * the ELF. Actions: 1 WAV start/copy, 2 stop, 3 params, 4 OPL copy, 5 OPL stop,
   * 6 OPL gain (volume 0..68; 68 compensates the Doom music 0.75 gain).
   * Slots 0..7 own groups A0..A7. Returns 0 on success, including ended params. */
  int (*audio)(uint32_t action, uint32_t slot, uint32_t handle,
               uint32_t volume, uint32_t pan, const void *data, uint32_t bytes);
  /* Optional append-only v1 extension. Presents one 512x320 indexed Doom
   * frame (163840 pixels followed by a 768-byte RGB888 palette) directly to
   * FT812. Returns zero only when the frame has been committed to FT812. */
  int (*video)(const void *frame, uint32_t bytes);
  /* Monotonic milliseconds for in-game diagnostics.  Optional: a null
   * callback leaves the counter at zero on non-ESP hosts. */
  uint32_t (*time_ms)(void);
  /* Optional tail: signal TS-Conf only after shared SPI is back in slave mode. */
  int (*video_bus_done)(void);
  /* Diagnostic only, caller has released TS SPI bus. 16 uint32 words:
   * in: magic FTD1, mode(0=query,1=hold,2=ID,3=RAM,4=role-only,
   * 5=Doom baseline without engine/audio), Hz, hold ms.
   * out: [4]error,[5]ID,[6]actual Hz,[7]elapsed us,[8]mismatches,
   * [9]restore error,[10]slave restore error,[11]completion error.
   * RAM scratch 0x0fff00..0x0fffff, backed up and restored.
   * Modes 1..4: no host commands, video reinit or FT SPI-width writes.
   * Mode 5 deliberately sets Doom video mode and tests 32 KiB at 0xf0000;
   * scratch contents are backed up/restored, video mode is not restored. */
  int (*ft_diag)(uint32_t *request, uint32_t bytes);
  /* One-shot Doom diagnostic, only after host bus release and before audio. */
  int (*video_preflight)(void);
  /* Append-only v1 tail. TICKS value=batch size; END value=return code.
   * Older firmware/ELFs remain usable without profiling. */
  void (*profile)(uint32_t event, uint32_t value);
  /* Experimental: 0 begin, 1 copy ElfWallColumn, 2 present Doom frame/palette,
   * 3 release, 4 export captured walls to writable 512x320 indexed framebuffer,
   * 5 present completed full framebuffer/palette, 6 capability probe returns
   * 0x53434e31 when actions 4/5 are supported.
   * Synchronous; never retains pointers into an ELF. */
  int (*wall)(uint32_t action, const void *data);
  /* Append-only v1 tail. Exact software sky rasterization, no FT/SPI access.
   * Synchronous, internally buffered; 0 means drawn. Absent/error: ELF uses
   * its original column loop. Neither source nor caller pointers are retained. */
  int (*sky)(const ElfSkyStrip *strip);
  /* Experimental host-owned SD: synchronous aligned 4096-byte WAD block.
   * Host must service requests while ELF is BUSY. NULL on production firmware.
   * No FT/master access is permitted during this callback. */
  int (*wad_sector)(uint32_t offset, void *sector);
  /* Late handoff: caller still owns no SPI bus. Requests ZX release only
   * after rendering/SD reads, presents, restores slave and signals CS. */
  int (*stream_video)(const void *frame, uint32_t bytes);
  /* Fixed-name files in the host's captured launch directory. Never paths.
   * op=0 open/read header,1 read next sector,2 create,3 write next,4 commit.
   * copy=0..11 (two generations for each of six slots), sector=512 bytes.
   * copy=12: DOOM.CFG, op=0 read or op=2 write 512 text bytes (parameter=512).
   * op=5: local Doom SPI configuration, copy=2/4 lines, parameter=26666000/40000000 Hz.
   * No menu SPI setting; ELF applies it once at startup from DOOM.CFG.
   * result 0=success,1=absent (open only),negative=error. */
  int (*save_sector)(uint32_t op,uint32_t copy,uint32_t parameter,void *sector);
  /* Generic transaction-scoped RAM_G upload.  Physical ownership is granted
   * by ZX through the same generation-tagged late handoff used by Doom. */
  int (*ft_ramg_write)(uint32_t address, const void *data, uint32_t bytes);
} ElfServices;
typedef struct ElfWallColumn {
  int32_t x, yl, yh, center, texturemid, iscale;
  const uint8_t *source, *colormap;
} ElfWallColumn;
#ifdef __cplusplus
void elf_services_init();
void elf_service_enter(uint32_t bit);
void elf_service_idle(uint32_t bit);
void elf_service_leave(uint32_t bit);
const ElfServices *elf_services_begin(int owner);
void elf_services_end();
void elf_services_release(int owner);
int elf_services_prepare_load(int owner);
// Helper task only: copy a report to a zero-wait queue after publishing READY.
// Formatting/UART happen in the independent low-priority logger task.
void elf_profile_publish();
bool elf_profile_active();
void elf_profile_ft_add(unsigned phase, uint32_t us);
void elf_profile_wall_sample(uint32_t capture, uint32_t exported, uint32_t clear, uint32_t columns);
#endif
