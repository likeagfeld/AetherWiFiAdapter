/* runs from RAM only; .bss is in the file, nobody clears it */
ENTRY(ch_entry)
MEMORY { iram (rwx) : org = 0x40080000, len = 0x8000  dram (rw) : org = 0x3FFB0000, len = 0x4000 }
SECTIONS {
  .text : ALIGN(4) { *(.iram1.dgstub) *(.iram1.dgstub_end) *(.literal .literal.* .text .text.* .iram1 .iram1.*) . = ALIGN(4); } > iram
  .data : ALIGN(4) { *(.rodata .rodata.* .data .data.* .dram1 .dram1.* .bss .bss.* COMMON) . = ALIGN(4); BYTE(0) . = ALIGN(4); } > dram
  /DISCARD/ : { *(.comment) *(.xt.prop*) *(.xtensa.info) *(.debug*) *(.eh_frame*) }
}
