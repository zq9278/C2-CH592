ENTRY(_entry)
MEMORY {
  RAM (rwx) : ORIGIN = 0x20004000, LENGTH = 0x0EC0
}
SECTIONS {
  .text 0x20004000 : {
    KEEP(*(.entry))
    *(.text .text.*)
    *(.highcode .highcode.*)
    *(.rodata .rodata.*)
    *(.data .data.*)
    . = ALIGN(4);
  } > RAM
  .bss : {
    __bss_start = .;
    *(.bss .bss.* COMMON)
    . = ALIGN(4);
    __bss_end = .;
  } > RAM
}
