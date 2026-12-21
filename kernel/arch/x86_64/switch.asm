; NovaOS — kernel thread context switch.
;
; void context_switch(uint64_t *save_rsp, uint64_t new_rsp)
;   Saves the callee-saved registers on the current stack, stores the stack
;   pointer in *save_rsp, loads new_rsp and restores that thread's registers.
;   The caller-saved registers are already saved by the C caller.
;
; thread_trampoline: first "return address" of a new thread. r12 = entry
;   function, r13 = its argument (set up by thread_create).

bits 64
section .text

global context_switch
context_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdi], rsp
    mov rsp, rsi
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

extern sched_thread_start
extern thread_exit

global thread_trampoline
thread_trampoline:
    and rsp, -16            ; ABI: 16-byte aligned at each call
    call sched_thread_start ; finish the switch (cleanup, enable interrupts)
    mov rdi, r13
    call r12
    mov edi, eax            ; return value becomes the exit code
    call thread_exit
    ud2                     ; thread_exit never returns

section .note.GNU-stack noalloc noexec nowrite progbits
