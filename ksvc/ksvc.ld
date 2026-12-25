SECTIONS { . = 0xFC0EE000; .text : { *(.text.entry) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.* .sdata .sdata.*) *(.bss .bss.* .sbss .sbss.* COMMON) }
 ASSERT(. <= 0xFC100000, "kernel service too large")
 /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) } }
