; NovaOS — ring 3 entry and the SYSCALL entry point.
;
; Scheduling is single-CPU (BSP) in Phase 5, so the kernel stack for the
; next SYSCALL is kept in a global that the scheduler updates on every
; switch (arch_thread_switch). With SMP scheduling this becomes per-CPU
; data reached through SWAPGS.

bits 64

%define USER_CS 0x23
%define USER_SS 0x1B

section .bss
global syscall_kernel_rsp
syscall_kernel_rsp: resq 1
syscall_user_rsp:   resq 1

section .text

; void user_enter(uint64_t rip, uint64_t rsp, uint64_t arg) — never returns.
; `arg` arrives in rdi (first argument of the user entry function).
global user_enter
user_enter:
    cli
    push USER_SS
    push rsi                ; user RSP
    push 0x202              ; RFLAGS: IF=1
    push USER_CS
    push rdi                ; user RIP
    mov rdi, rdx            ; argument for the user code
    ; Do not leak kernel values to user mode.
    xor eax, eax
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor esi, esi
    xor ebp, ebp
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    iretq

; SYSCALL: rax = number, args in rdi, rsi, rdx, r10, r8, r9.
; The CPU put the user RIP in rcx and RFLAGS in r11; IF is cleared by FMASK.
extern syscall_dispatch
global syscall_entry
syscall_entry:
    mov [rel syscall_user_rsp], rsp
    mov rsp, [rel syscall_kernel_rsp]
    push qword [rel syscall_user_rsp]   ; struct syscall_frame (top field)
    push rcx
    push r11
    push rax
    push rdi
    push rsi
    push rdx
    push r10
    push r8
    push r9
    mov rdi, rsp                        ; struct syscall_frame *
    sti                                 ; syscalls are preemptible
    call syscall_dispatch               ; result in rax
    cli
    pop r9
    pop r8
    pop r10
    pop rdx
    pop rsi
    pop rdi
    add rsp, 8                          ; saved rax (replaced by the result)
    pop r11
    pop rcx
    pop rsp                             ; back to the user stack
    o64 sysret

section .note.GNU-stack noalloc noexec nowrite progbits
