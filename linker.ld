OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

SECTIONS
{
    . = 0x100000;

    .multiboot2 ALIGN(8) : {
        *(.multiboot2)
    }

    .text : ALIGN(4096) {
        __text_start = .;
        *(.text)
        *(.text.*)
        __text_end = .;
    }

    .rodata : ALIGN(4096) {
        __rodata_start = .;
        *(.rodata)
        *(.rodata.*)
        . = ALIGN(4096);
        __rodata_end = .;
    }

    .data : ALIGN(4096) {
        *(.data)
        *(.data.*)
    }

    .pci_drivers : ALIGN(8) SUBALIGN(8) {
        __pci_drivers_start = .;
        *(.pci_drivers)
        __pci_drivers_end = .;
    }

    .fs_init : ALIGN(8) {
        __start_fs_init = .;
        *(.fs_init)
        *(.w.fs_init)
        __stop_fs_init = .;
    }

    .bss : ALIGN(4096) {
        __bss_start = .;
        *(COMMON)
        *(.bss)
        *(.bss.*)
        . = ALIGN(4096);
        __bss_end = .;
    }
}
