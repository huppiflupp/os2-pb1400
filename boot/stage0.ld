/* stage0: one segment at 8 MB; what it carries is copied down before the shim reads the boot image over it. */
ENTRY(_start)
PHDRS { all PT_LOAD FLAGS(7); }
SECTIONS { . = 0x00800000; .text : { KEEP(*(.text.start)) *(.text .text.* .rodata*) } :all
 /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) } }
