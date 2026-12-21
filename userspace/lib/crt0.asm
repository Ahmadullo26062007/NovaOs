; NovaOS SDK — program entry: aligns the stack, calls main(), exits.
bits 64
section .text
extern main
extern exit
global _start
_start:
    xor ebp, ebp            ; end of the frame-pointer chain
    and rsp, -16
    call main
    mov edi, eax
    call exit
    ud2

section .note.GNU-stack noalloc noexec nowrite progbits
