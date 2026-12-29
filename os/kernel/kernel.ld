ENTRY(_start)
SECTIONS {
    . = LINK_AT;
    .text : { KEEP(*(.start)) *(.text*) }
    .rodata : ALIGN(16) { *(.rodata*) }
    .data : ALIGN(16) { *(.data*) . = ALIGN(64); }
    _image_end = .;
    .bss (NOLOAD) : ALIGN(64) { _bss = .; *(.bss*) *(COMMON) . = ALIGN(64); _bss_end = .; }
    .stacks (NOLOAD) : ALIGN(64) { pixels = .; . += 4096000; . += 0x4000; _fault_stack = .; . += 0x40000; _stack = .; }
    _end = .;
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
