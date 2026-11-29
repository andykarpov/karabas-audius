; uint16_t js_run(const uint8_t *p, uint16_t n)  (src/json.c, the plain bytes of a string)
; HL = p, DE = n; returns in DE the bytes taken (sdcccall 1). Stops before '"' or '\', after n bytes,
; or (copy mode) before a byte that finds no room. Copy mode: _js_rroom > 0 at the call, the bytes
; go to _js_rdst; both are moved on. Skip mode: _js_rroom = 0, nothing is stored and there is no stop
; for room. The C version for the host is in json.c (#ifndef __SDCC).
        .module jsrun
        .area   _BANK2

_js_run::
        push    de              ; n, to count what was taken
        ld      b, d
        ld      c, e
        ld      a, (_js_rroom)
        or      a
        jr      z, skip
        exx
        ld      hl, (_js_rdst)
        ld      b, a            ; B' = room
        exx
copy:   ld      a, b
        or      c
        jr      z, cdone
        ld      a, (hl)
        cp      #0x22
        jr      z, cdone
        cp      #0x5C
        jr      z, cdone
        exx
        inc     b
        dec     b
        jr      z, cfull
        ld      (hl), a
        inc     hl
        dec     b
        exx
        inc     hl
        dec     bc
        jr      copy
cfull:  exx
cdone:  exx
        ld      (_js_rdst), hl
        ld      a, b
        ld      (_js_rroom), a
        exx
        jr      done

skip:   ld      a, b
        or      c
        jr      z, done
        ld      a, (hl)
        cp      #0x22
        jr      z, done
        cp      #0x5C
        jr      z, done
        inc     hl
        dec     bc
        jr      skip

done:   pop     hl              ; n
        or      a
        sbc     hl, bc          ; n - left
        ex      de, hl
        ret

; uint16_t js_skip(const uint8_t *p, uint16_t n)  (src/json.c: a value skipped whole)
; HL = p, DE = n; returns in DE the bytes taken. State in _sk_depth (containers open inside the
; value), _sk_str (in a string), _sk_esc (after a backslash), _sk_done (1: the value is over; a
; delimiter of the parent , } ] is not taken). Registers: BC = bytes left, D = depth, E = esc.
_js_skip::
        push    de              ; n
        ld      b, d
        ld      c, e
        ld      a, (_sk_depth)
        ld      d, a
        ld      a, (_sk_esc)
        ld      e, a
        ld      a, (_sk_str)
        or      a
        jr      nz, sk_str_in
sk_out: ld      a, b            ; outside a string
        or      c
        jr      z, sk_save0
        ld      a, (hl)
        cp      #0x22
        jr      z, sk_quote
        cp      #0x7B           ; {
        jr      z, sk_open
        cp      #0x5B           ; [
        jr      z, sk_open
        cp      #0x7D           ; }
        jr      z, sk_close
        cp      #0x5D           ; ]
        jr      z, sk_close
        cp      #0x2C           ; ,
        jr      z, sk_comma
sk_next:
        inc     hl
        dec     bc
        jr      sk_out
sk_open:
        inc     d
        jr      sk_next
sk_close:
        ld      a, d
        or      a
        jr      z, sk_fin       ; the parent closes: a bare value ended, the bracket is not taken
        dec     d
        jr      nz, sk_next
        inc     hl              ; the value's own bracket: taken
        dec     bc
        jr      sk_fin
sk_comma:
        ld      a, d
        or      a
        jr      z, sk_fin
        jr      sk_next
sk_quote:
        inc     hl
        dec     bc
        ld      e, #0
sk_str_in:                      ; in a string, E = 1 after a backslash
        ld      a, e
        or      a
        jr      z, sk_sloop
        ld      a, b
        or      c
        jr      z, sk_save1
        ld      e, #0
        inc     hl              ; the escaped byte
        dec     bc
sk_sloop:
        ld      a, b
        or      c
        jr      z, sk_save1
        ld      a, (hl)
        inc     hl
        dec     bc
        cp      #0x22
        jr      z, sk_squote
        cp      #0x5C
        jr      nz, sk_sloop
        ld      a, b            ; a backslash: the next byte is skipped
        or      c
        jr      z, sk_esc_save
        inc     hl
        dec     bc
        jr      sk_sloop
sk_esc_save:
        ld      e, #1
        jr      sk_save1
sk_squote:
        ld      a, d
        or      a
        jr      nz, sk_out      ; a string inside a container
sk_fin: ld      a, #1           ; a string value (its quote taken), or the end found above
        ld      (_sk_done), a
sk_save0:
        xor     a
        ld      (_sk_str), a
        jr      sk_save
sk_save1:
        ld      a, #1
        ld      (_sk_str), a
sk_save:
        ld      a, d
        ld      (_sk_depth), a
        ld      a, e
        ld      (_sk_esc), a
        pop     hl              ; n
        or      a
        sbc     hl, bc          ; n - left
        ex      de, hl
        ret
