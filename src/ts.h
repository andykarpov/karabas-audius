// TS-Conf registers (ports #nnAF, nn = register) and the memory map.
// Register numbers and bits after zx-evo pentevo/docs/TSconf and the tsconf RTL.
#pragma once
#include <stdint.h>

__sfr __banked __at(0x00AF) TS_VCONFIG;
__sfr __banked __at(0x0FAF) TS_BORDER;
__sfr __banked __at(0x10AF) TS_PAGE0;
__sfr __banked __at(0x11AF) TS_PAGE1;
__sfr __banked __at(0x12AF) TS_PAGE2;
__sfr __banked __at(0x13AF) TS_PAGE3;
__sfr __banked __at(0x20AF) TS_SYSCONFIG;
__sfr __banked __at(0x21AF) TS_MEMCONFIG;
__sfr __banked __at(0x2AAF) TS_INTMASK;

// VConfig bit 2: the picture of the FT812 instead of the TS-Conf video (VDAC2; video_top.v vconf[2],
// on the Karabas the HDMI / VGA mux of the FT812). In the VDAC2 RTL the FT INT
// replaces the LINE interrupt; IntMask=1 still selects the independent TS frame.
#define VID_FT        0x04
#define VID_NOGFX     0x20

// Z-controller SPI (zports.v): #77 = chip selects, #57 = data (a write sends a byte, a read returns
// the byte of the previous exchange and starts one with #FF)
__sfr __at(0x77) SPI_CTRL;
__sfr __at(0x57) SPI_DATA;
#define SPI_FT_ON     0x07    // FT812 CS low
#define SPI_OFF       0x03    // nothing selected (bit 0 must stay 1)

// Memory map (crt0.s, bank.h): window 0 = common code + data + stack (page #20), windows 1 + 2 = the
// current bank (pages #30 + 2n, #31 + 2n), window 3 = paged buffers.
#define PG_COMMON     0x20
#define PG_SCRATCH    0x23
#define PG_BANK(n)    (0x30 + 2 * (n))
#define WIN3          ((uint8_t *)0xC000)
#define PG_JSON       0x40    // a 16 KB piece of a response being parsed (net.c)
#define PG_TRACKS     0x90    // LISTS x TRACK_PAGES pages of track records, 32 of 512 bytes each
#define TRACK_PAGES   4
#define LISTS         4       // trending, search, genre, artist (net.h)
#define PG_HOSTS      0x48    // the host table (hosts.c)
#define PG_ASSET_ELF  0x50    // size + AUDIUS.ELF, uploaded once before this page is reused
// #A0: the record of a track that plays while its list is fetched again (ui.c, record LISTS * 128)
#define PG_THUMB      0xA1    // THUMB_SLOTS pages: the cache of the 150x150 JPEGs (net.c), one each
#define THUMB_SLOTS   31
#define PG_BIG        0xC0    // BIG_SLOTS x BIG_PAGES: the cache of the 480x480 JPEGs (up to 128 KB)
#define BIG_SLOTS     4
#define BIG_PAGES     8

extern volatile uint16_t ticks;   // frames since start (IM 1 handler of crt0.s)
// Interrupts are on from the first EI on (IRQ_START), never off for long. A short atomic part
// uses IRQ_OFF / IRQ_ON, not __critical: SDCC saves IFF by LD A,I, and a frame interrupt taken
// during it reads as "off" (the NMOS Z80 flaw, T80 too): the part ended without EI and the
// frames stopped for good (ticks frozen: every timeout of wait() fell to its loop budget).
extern volatile uint8_t irq_on;
#define IRQ_START() do { irq_on = 1; __asm__("ei"); } while (0)
#define IRQ_OFF() __asm__("di")
#define IRQ_ON() do { if (irq_on) __asm__("ei"); } while (0)
extern volatile uint8_t page3;    // the shadow of Page3
#define PAGE3(p) do { page3 = (p); TS_PAGE3 = page3; } while (0)
