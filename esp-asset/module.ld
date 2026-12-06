OUTPUT_ARCH(xtensa)
ENTRY(audius_asset_entry)
PROVIDE(jd_prepare = 0x40000858);
PROVIDE(jd_decomp = 0x40000864);
PHDRS { image PT_LOAD FILEHDR PHDRS FLAGS(7); }
SECTIONS
{
  . = SIZEOF_HEADERS;
  .hash : { *(.hash) } :image
  .dynsym : { *(.dynsym) } :image
  .dynstr : { *(.dynstr) } :image
  .rela.dyn : { *(.rela*) } :image
  .dynamic : { *(.dynamic) } :image
  .got : { *(.got) *(.got.plt) } :image
  .got.loc : { *(.got.loc) } :image
  .text ALIGN(16) : { *(.literal .literal.*) *(.text .text.*) } :image
  .rodata ALIGN(16) : { *(.rodata .rodata.*) } :image
  .data ALIGN(16) : { *(.data.rel.ro .data.rel.ro.*) *(.data .data.*) *(.sdata .sdata.*) . = ALIGN(16); } :image
  .bss ALIGN(16) (NOLOAD) : { *(.bss .bss.*) *(.sbss .sbss.*) *(COMMON) } :image
  /DISCARD/ : { *(.interp) *(.comment) *(.xtensa.info) *(.xt.lit) *(.xt.prop) *(.eh_frame*) *(.debug*) }
}
