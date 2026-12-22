/* ntdll.dll — the parts of exception handling that must be assembly.
 *
 * nova_exc_entry      first code after a CPU exception (the kernel jumps
 *                     here, rdi = struct nova_exception on the stack)
 * RtlCaptureContext   CONTEXT of the caller
 * nova_restore_context  loads a CONTEXT and jumps to its Rip
 *
 * CONTEXT offsets (x64 Windows): EFlags 0x44, Rax 0x78, Rcx 0x80, Rdx 0x88,
 * Rbx 0x90, Rsp 0x98, Rbp 0xA0, Rsi 0xA8, Rdi 0xB0, R8..R15 0xB8..0xF0,
 * Rip 0xF8, FltSave (FXSAVE image) 0x100; size 0x4D0.
 */
        .text

/* Frame of nova_exc_entry (rsp after its prologue):
 *   0x000  shadow space for the call
 *   0x020  CONTEXT of the faulting code (filled by nova_exc_dispatch)
 *   0x4F0  machine frame: Rip, Cs, EFlags, Rsp, Ss of the faulting code
 * Its unwind info says exactly that: the non-volatile registers are
 * "saved" in the CONTEXT and a machine frame was "pushed", so RtlUnwindEx
 * unwinds from the dispatcher straight back into the faulting function. */
        .globl  nova_exc_entry
        .def    nova_exc_entry; .scl 2; .type 32; .endef
        .seh_proc nova_exc_entry
nova_exc_entry:
        .seh_pushframe
        subq    $0x518, %rsp            /* entry rsp % 16 == 8 -> now 16-aligned */
        .seh_stackalloc 0x4F0
        .seh_savereg %rbx, 0x20+0x90
        .seh_savereg %rbp, 0x20+0xA0
        .seh_savereg %rsi, 0x20+0xA8
        .seh_savereg %rdi, 0x20+0xB0
        .seh_savereg %r12, 0x20+0xD8
        .seh_savereg %r13, 0x20+0xE0
        .seh_savereg %r14, 0x20+0xE8
        .seh_savereg %r15, 0x20+0xF0
        .seh_savexmm %xmm6, 0x20+0x200
        .seh_savexmm %xmm7, 0x20+0x210
        .seh_savexmm %xmm8, 0x20+0x220
        .seh_savexmm %xmm9, 0x20+0x230
        .seh_savexmm %xmm10, 0x20+0x240
        .seh_savexmm %xmm11, 0x20+0x250
        .seh_savexmm %xmm12, 0x20+0x260
        .seh_savexmm %xmm13, 0x20+0x270
        .seh_savexmm %xmm14, 0x20+0x280
        .seh_savexmm %xmm15, 0x20+0x290
        .seh_endprologue
        fxsave  0x20+0x100(%rsp)        /* SSE state is still the faulting code's */
        movq    %rdi, %rcx              /* struct nova_exception * */
        leaq    0x20(%rsp), %rdx        /* CONTEXT * */
        leaq    0x4F0(%rsp), %r8        /* machine frame */
        call    nova_exc_dispatch       /* does not return */
        ud2
        .seh_endproc

        .globl  RtlCaptureContext
        .def    RtlCaptureContext; .scl 2; .type 32; .endef
RtlCaptureContext:                      /* rcx = CONTEXT * (16-aligned) */
        pushfq
        movq    %rax, 0x78(%rcx)
        movq    %rcx, 0x80(%rcx)
        movq    %rdx, 0x88(%rcx)
        movq    %rbx, 0x90(%rcx)
        movq    %rbp, 0xA0(%rcx)
        movq    %rsi, 0xA8(%rcx)
        movq    %rdi, 0xB0(%rcx)
        movq    %r8,  0xB8(%rcx)
        movq    %r9,  0xC0(%rcx)
        movq    %r10, 0xC8(%rcx)
        movq    %r11, 0xD0(%rcx)
        movq    %r12, 0xD8(%rcx)
        movq    %r13, 0xE0(%rcx)
        movq    %r14, 0xE8(%rcx)
        movq    %r15, 0xF0(%rcx)
        leaq    16(%rsp), %rax          /* caller's rsp after our return */
        movq    %rax, 0x98(%rcx)
        movq    8(%rsp), %rax           /* return address = caller's rip */
        movq    %rax, 0xF8(%rcx)
        popq    %rax
        movl    %eax, 0x44(%rcx)
        fxsave  0x100(%rcx)
        stmxcsr 0x34(%rcx)
        movw    %cs, 0x38(%rcx)
        movw    %ds, 0x3A(%rcx)
        movw    %es, 0x3C(%rcx)
        movw    %fs, 0x3E(%rcx)
        movw    %gs, 0x40(%rcx)
        movw    %ss, 0x42(%rcx)
        movl    $0x10000F, 0x30(%rcx)   /* CONTEXT_FULL | CONTEXT_SEGMENTS */
        movq    0x78(%rcx), %rax
        ret

/* rcx = CONTEXT *, which must lie deeper in the stack than the target
 * Rsp (the caller copies it into its own frame): Rip and EFlags are first
 * written just below the target Rsp, then popped from there. */
        .globl  nova_restore_context
        .def    nova_restore_context; .scl 2; .type 32; .endef
nova_restore_context:
        fxrstor 0x100(%rcx)
        movq    0x98(%rcx), %rax
        subq    $16, %rax
        movq    0xF8(%rcx), %rdx
        movq    %rdx, 8(%rax)
        movl    0x44(%rcx), %edx
        movq    %rdx, (%rax)
        movq    0x88(%rcx), %rdx
        movq    0x90(%rcx), %rbx
        movq    0xA0(%rcx), %rbp
        movq    0xA8(%rcx), %rsi
        movq    0xB0(%rcx), %rdi
        movq    0xB8(%rcx), %r8
        movq    0xC0(%rcx), %r9
        movq    0xC8(%rcx), %r10
        movq    0xD0(%rcx), %r11
        movq    0xD8(%rcx), %r12
        movq    0xE0(%rcx), %r13
        movq    0xE8(%rcx), %r14
        movq    0xF0(%rcx), %r15
        movq    %rax, %rsp
        movq    0x78(%rcx), %rax
        movq    0x80(%rcx), %rcx
        popfq
        ret
