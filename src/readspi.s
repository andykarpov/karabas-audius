; FT_READ_AB only. Same SPI port and hardware SCK as spi_in; extra CPU
; instructions leave gaps between exchanges, never change the SPI mode.
; SDCC ABI: HL=destination, DE=count. Caller guarantees 1..16 bytes.
        .module readspi
        .area _CODE
_spi_in_paced::
        ld      b, e
        ld      c, #0x57
1$:     in      a, (c)           ; previous byte returned, next exchange starts
        ld      (hl), a
        inc     hl
        nop
        nop
        nop
        nop                     ; present after LAST IN too, before CS rises
        djnz    1$
        ret
