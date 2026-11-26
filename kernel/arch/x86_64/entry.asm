[bits 32]
global _start
extern kernel_main
extern __bss_start
extern __bss_end

section .multiboot2
align 8
header_start:
    dd 0xe85250d6
    dd 0
    dd header_end - header_start
    dd 0x100000000 - (0xe85250d6 + 0 + (header_end - header_start))

    ; No framebuffer request: GRUB keeps its text console and cannot fail in
    ; firmware/GOP mode setting before kernel entry.  UTMS uses its own
    ; drm_scratch buffer and native i915 modeset, so the handoff is optional.

    align 8
    dw 6
    dw 0
    dd 8

    align 8
    dw 0
    dw 0
    dd 8
header_end:

section .bss
align 16
stack_bottom:
    resb 65536
stack_top:

global multiboot_info
multiboot_info:
    resb 8192

section .text
_start:
    cli
    ; Ultra-early marker: prove the multiboot handoff reached the kernel entry
    ; before any paging or C runtime is set up.  Four bright-yellow letters.
    mov word [0xB8000], 0x0F55
    mov word [0xB8002], 0x0F54
    mov word [0xB8004], 0x0F4D
    mov word [0xB8006], 0x0F53

    mov esi, ebx

    mov ecx, __bss_end
    mov eax, __bss_start
    sub ecx, eax
    mov edi, __bss_start
    xor eax, eax
    rep stosb

    mov [multiboot_info], esi

    ; Setup paging
    mov edi, 0x1000
    mov cr3, edi
    xor eax, eax
    mov ecx, 4096
    rep stosd

    mov edi, 0x1000
    mov eax, 0x2000
    or eax, 3
    mov [edi], eax

    mov eax, 0x4000
    or eax, 3
    mov [edi + 510*8], eax

    mov edi, 0x2000
    mov eax, 0x3000
    or eax, 3
    mov [edi], eax

    mov edi, 0x4000
    mov eax, 0x5000
    or eax, 3
    mov [edi], eax

    ; Identity map first 1GB
    mov edi, 0x3000
    mov eax, 0x83
    mov ecx, 512
.map_pd:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    loop .map_pd

    ; Higher-half mapping (0xFFFF FF80 0000 0000)
    mov edi, 0x5000
    mov eax, 0x83
    mov ecx, 512
.map_pd2:
    mov [edi], eax
    add eax, 0x200000
    add edi, 8
    loop .map_pd2

    ; Enable PAE
    mov eax, cr4
    or eax, 1 << 5
    mov cr4, eax

    ; Enable Long Mode
    mov ecx, 0xC0000080
    rdmsr
    or eax, 1 << 8
    wrmsr

    ; Enable Paging
    mov eax, cr0
    or eax, 0x80000001
    mov cr0, eax

    lgdt [temp_gdt_ptr]
    jmp 0x08:start64

[bits 64]
default rel

start64:
    cli
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov rsp, stack_top
    mov rbp, rsp

    mov rdi, [multiboot_info]
    call kernel_main

.halt:
    cli
    hlt
    jmp .halt

section .data
align 16
temp_gdt:
    dq 0x0000000000000000
    dq 0x00af9a000000ffff
    dq 0x00cf92000000ffff
temp_gdt_ptr:
    dw $ - temp_gdt - 1
    dd temp_gdt

section .note.GNU-stack noalloc noexec nowrite progbits
