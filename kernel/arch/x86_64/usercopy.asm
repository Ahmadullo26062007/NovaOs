; NovaOS — fault-tolerant copies between kernel and user memory.
;
;   int64_t user_copy(void *dst, const void *src, size_t n)  -> 0 or -14
;
; If the user side is unmapped (e.g. another thread called munmap), the
; page fault handler sees RIP == user_copy_insn and resumes at
; user_copy_fixup instead of panicking. With SMAP the access window is
; opened with STAC and closed with CLAC.

bits 64
section .bss
global smap_enabled
smap_enabled: resb 1

section .text
global user_copy
global user_copy_insn
global user_copy_fixup
user_copy:
    mov rcx, rdx
    cmp byte [rel smap_enabled], 0
    je user_copy_insn
    stac
user_copy_insn:
    rep movsb
    cmp byte [rel smap_enabled], 0
    je .done
    clac
.done:
    xor eax, eax
    ret
user_copy_fixup:
    cmp byte [rel smap_enabled], 0
    je .fail
    clac
.fail:
    mov rax, -14
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
