; NovaOS — interrupt entry stubs for all 256 vectors.
;
; Every stub leaves the stack in the same shape (struct interrupt_frame):
;   [ss, rsp, rflags, cs, rip]  pushed by the CPU
;   error_code                  pushed by the CPU or a dummy 0
;   vector                      pushed by the stub
;   rax ... r15                 pushed by isr_common
; and then calls interrupt_dispatch(struct interrupt_frame *).

bits 64
section .text

extern interrupt_dispatch

; Vectors for which the CPU pushes an error code.
%define HAS_ERROR(v) ((v) == 8 || (v) == 10 || (v) == 11 || (v) == 12 || \
                      (v) == 13 || (v) == 14 || (v) == 17 || (v) == 21 || \
                      (v) == 29 || (v) == 30)

%macro ISR 1
isr_%1:
%if HAS_ERROR(%1) == 0
    push qword 0                ; dummy error code
%endif
    push qword %1               ; vector number
    jmp isr_common
%endmacro

isr_common:
    ; From ring 3? (CS of the interrupted code is at [rsp+24] here)
    test qword [rsp + 24], 3
    jz .kernel_gs
    swapgs
.kernel_gs:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    cld                         ; SysV ABI requires DF = 0
    mov rdi, rsp                ; arg0: struct interrupt_frame *
    ; The frame is 22 qwords (176 bytes); since the CPU aligns RSP to 16
    ; before pushing ss, RSP is 16-byte aligned here as the ABI requires.
    call interrupt_dispatch

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16                 ; drop vector + error code
    test qword [rsp + 8], 3     ; returning to ring 3?
    jz .iret
    swapgs
.iret:
    iretq

%assign i 0
%rep 256
ISR i
%assign i i + 1
%endrep

section .rodata
global isr_stub_table
align 8
isr_stub_table:
%assign i 0
%rep 256
    dq isr_ %+ i
%assign i i + 1
%endrep

; Mark the stack non-executable for GNU ld.
section .note.GNU-stack noalloc noexec nowrite progbits
