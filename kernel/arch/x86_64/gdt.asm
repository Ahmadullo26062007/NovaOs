; NovaOS — load a new GDT and reload all segment registers.
;
;   void gdt_load(const struct gdtr *gdtr, uint16_t code_sel, uint16_t data_sel);
;   rdi = gdtr, si = code selector, dx = data selector

bits 64
section .text

global gdt_load
gdt_load:
    lgdt [rdi]

    mov ds, dx
    mov es, dx
    mov ss, dx
    xor eax, eax            ; FS/GS: null selector (bases come from MSRs later)
    mov fs, ax
    mov gs, ax

    ; Reload CS with a far return: push selector, push target, retfq.
    movzx rsi, si
    push rsi
    lea rax, [rel .reload_cs]
    push rax
    retfq
.reload_cs:
    ret

global tss_load
; void tss_load(uint16_t selector)
tss_load:
    ltr di
    ret

; Mark the stack non-executable for GNU ld.
section .note.GNU-stack noalloc noexec nowrite progbits
