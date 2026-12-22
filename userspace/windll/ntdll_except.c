/* ntdll.dll — structured exception handling (SEH) for x64, Phase 8.5c.
 *
 * CPU exception in user mode -> kernel pushes struct nova_exception and
 * jumps to nova_exc_entry (ntdll_asm.S) -> nova_exc_dispatch builds a
 * CONTEXT and EXCEPTION_RECORD -> RtlDispatchException: vectored
 * handlers, then the frames' language handlers found through .pdata /
 * .xdata (RtlLookupFunctionEntry + RtlVirtualUnwind). A handler that
 * accepts the exception (e.g. __C_specific_handler for __except) calls
 * RtlUnwindEx, which runs the __finally blocks / unwind handlers of the
 * frames in between and resumes in the target frame.
 *
 * Not handled (documented): code in an epilogue is unwound as if it were
 * in the body; nested/collided unwinds are treated as "continue search";
 * stack overflow cannot be delivered (no room on the stack) and kills.
 */
#include "nt.h"
#include <nova/syscall.h>

PVOID nova_module_base(int i);
void *memset(void *, int, size_t);
HANDLE nova_process_heap(void);
void nova_restore_context(CONTEXT *);                /* ntdll_asm.S */
DLLEXPORT void NTAPI RtlCaptureContext(CONTEXT *);   /* ntdll_asm.S */
DLLEXPORT PVOID NTAPI RtlAllocateHeap(HANDLE, ULONG, SIZE_T);
DLLEXPORT BOOLEAN NTAPI RtlFreeHeap(HANDLE, ULONG, PVOID);
DLLEXPORT NTSTATUS NTAPI NtTerminateProcess(HANDLE, NTSTATUS);
DLLEXPORT NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, PVOID, PVOID, IO_STATUS_BLOCK *,
                                     const void *, ULONG, LARGE_INTEGER *, PULONG);

#define MAX_FRAMES 512

static void print(const char *s)
{
    IO_STATUS_BLOCK io;
    ULONG n = 0;
    while (s[n])
        n++;
    NtWriteFile(NOVA_HANDLE_STDERR, NULL, NULL, NULL, &io, s, n, NULL, NULL);
}

static void print_hex(uint64_t v)
{
    char b[19] = "0x";
    int digits = 1;
    for (uint64_t t = v >> 4; t; t >>= 4)
        digits++;
    for (int i = 0; i < digits; i++)
        b[2 + digits - 1 - i] = "0123456789abcdef"[(v >> (4 * i)) & 15];
    b[2 + digits] = 0;
    print(b);
}

/* ------------------------------------------------------------ .pdata lookup */

struct pe_dir { ULONG rva, size; };

/* Image size and exception directory of a mapped image. */
static int image_info(uint64_t base, ULONG *size, struct pe_dir *pdata)
{
    const BYTE *b = (const BYTE *)base;
    if (b[0] != 'M' || b[1] != 'Z')
        return 0;
    const BYTE *nt = b + *(const ULONG *)(b + 0x3C);
    const BYTE *opt = nt + 24;                       /* PE32+ optional header */
    *size = *(const ULONG *)(opt + 56);              /* SizeOfImage */
    ULONG ndirs = *(const ULONG *)(opt + 108);
    if (ndirs > 3)
        *pdata = *(const struct pe_dir *)(opt + 112 + 3 * 8);   /* IMAGE_DIRECTORY_ENTRY_EXCEPTION */
    else
        pdata->rva = pdata->size = 0;
    return 1;
}

DLLEXPORT RUNTIME_FUNCTION *NTAPI RtlLookupFunctionEntry(uint64_t pc, uint64_t *image_base,
                                                         PVOID history)
{
    (void)history;
    for (int i = 0;; i++) {
        uint64_t base = (uint64_t)nova_module_base(i);
        if (!base)
            return NULL;
        ULONG size;
        struct pe_dir pd;
        if (pc < base || !image_info(base, &size, &pd) || pc >= base + size)
            continue;
        *image_base = base;
        RUNTIME_FUNCTION *fn = (RUNTIME_FUNCTION *)(base + pd.rva);
        ULONG rva = (ULONG)(pc - base);
        int lo = 0, hi = (int)(pd.size / sizeof(RUNTIME_FUNCTION)) - 1;
        while (lo <= hi) {                           /* sorted by BeginAddress */
            int mid = (lo + hi) / 2;
            if (rva < fn[mid].BeginAddress)
                hi = mid - 1;
            else if (rva >= fn[mid].EndAddress)
                lo = mid + 1;
            else
                return &fn[mid];
        }
        return NULL;                                 /* in the image, but a leaf */
    }
}

/* ------------------------------------------------------------ unwinding */

enum {
    UWOP_PUSH_NONVOL = 0, UWOP_ALLOC_LARGE = 1, UWOP_ALLOC_SMALL = 2, UWOP_SET_FPREG = 3,
    UWOP_SAVE_NONVOL = 4, UWOP_SAVE_NONVOL_FAR = 5, UWOP_SAVE_XMM128 = 8,
    UWOP_SAVE_XMM128_FAR = 9, UWOP_PUSH_MACHFRAME = 10,
};

struct unwind_info {
    BYTE version_flags;                              /* version:3, flags:5 */
    BYTE prolog_size;
    BYTE count;
    BYTE frame;                                      /* register:4, offset:4 */
    USHORT codes[];                                  /* {offset:8, op:4, info:4} */
};

static uint64_t *reg_ptr(CONTEXT *c, unsigned r) { return &c->Rax + r; }
static M128A *xmm_ptr(CONTEXT *c, unsigned r) { return (M128A *)(c->FltSave + 0xA0) + r; }

static unsigned code_slots(USHORT code)
{
    unsigned op = (code >> 8) & 15, info = code >> 12;
    switch (op) {
    case UWOP_ALLOC_LARGE:     return info ? 3 : 2;
    case UWOP_SAVE_NONVOL:     return 2;
    case UWOP_SAVE_NONVOL_FAR: return 3;
    case UWOP_SAVE_XMM128:     return 2;
    case UWOP_SAVE_XMM128_FAR: return 3;
    default:                   return 1;
    }
}

/* Undoes the prologue of the function at `pc` in *ctx, which becomes the
 * caller's context. Returns the frame's handler of the requested type. */
DLLEXPORT PEXCEPTION_ROUTINE NTAPI RtlVirtualUnwind(ULONG type, uint64_t base, uint64_t pc,
                                                    RUNTIME_FUNCTION *fn, CONTEXT *ctx,
                                                    PVOID *handler_data, uint64_t *frame,
                                                    PVOID ctx_pointers)
{
    (void)ctx_pointers;
    struct unwind_info *ui = (struct unwind_info *)(base + fn->UnwindData);
    uint64_t offset = pc - (base + fn->BeginAddress);
    bool in_prolog = offset < ui->prolog_size;
    unsigned freg = ui->frame & 15, foff = ui->frame >> 4;

    /* Establisher frame: the frame register (minus its offset) once the
     * prologue has set it, otherwise rsp. */
    *frame = ctx->Rsp;
    if (freg) {
        bool set = !in_prolog;
        for (unsigned i = 0; i < ui->count && !set; i += code_slots(ui->codes[i]))
            if (((ui->codes[i] >> 8) & 15) == UWOP_SET_FPREG && (ui->codes[i] & 0xFF) <= offset)
                set = true;
        if (set)
            *frame = *reg_ptr(ctx, freg) - foff * 16;
    }

    PEXCEPTION_ROUTINE handler = NULL;
    BYTE flags = ui->version_flags >> 3;
    if ((flags & type) && !in_prolog) {
        ULONG *h = (ULONG *)&ui->codes[(ui->count + 1) & ~1u];
        handler = (PEXCEPTION_ROUTINE)(base + h[0]);
        *handler_data = h + 1;
    }

    bool mach_frame = false;
    for (;;) {
        for (unsigned i = 0; i < ui->count; i += code_slots(ui->codes[i])) {
            USHORT c = ui->codes[i];
            unsigned op = (c >> 8) & 15, info = c >> 12;
            if (in_prolog && (c & 0xFF) > offset)
                continue;                            /* not executed yet */
            switch (op) {
            case UWOP_PUSH_NONVOL:
                *reg_ptr(ctx, info) = *(uint64_t *)ctx->Rsp;
                ctx->Rsp += 8;
                break;
            case UWOP_ALLOC_LARGE:
                ctx->Rsp += info ? *(ULONG *)&ui->codes[i + 1] : ui->codes[i + 1] * 8u;
                break;
            case UWOP_ALLOC_SMALL:
                ctx->Rsp += info * 8 + 8;
                break;
            case UWOP_SET_FPREG:
                ctx->Rsp = *reg_ptr(ctx, freg) - foff * 16;
                break;
            case UWOP_SAVE_NONVOL:
                *reg_ptr(ctx, info) = *(uint64_t *)(*frame + ui->codes[i + 1] * 8u);
                break;
            case UWOP_SAVE_NONVOL_FAR:
                *reg_ptr(ctx, info) = *(uint64_t *)(*frame + *(ULONG *)&ui->codes[i + 1]);
                break;
            case UWOP_SAVE_XMM128:
                *xmm_ptr(ctx, info) = *(M128A *)(*frame + ui->codes[i + 1] * 16u);
                break;
            case UWOP_SAVE_XMM128_FAR:
                *xmm_ptr(ctx, info) = *(M128A *)(*frame + *(ULONG *)&ui->codes[i + 1]);
                break;
            case UWOP_PUSH_MACHFRAME:
                if (info)
                    ctx->Rsp += 8;                   /* error code */
                ctx->Rip = *(uint64_t *)ctx->Rsp;
                ctx->EFlags = (ULONG)*(uint64_t *)(ctx->Rsp + 16);
                ctx->Rsp = *(uint64_t *)(ctx->Rsp + 24);
                mach_frame = true;
                break;
            default:
                break;                               /* unknown: ignored */
            }
        }
        if (!((ui->version_flags >> 3) & UNW_FLAG_CHAININFO))
            break;
        /* Chained info: the parent function's codes apply in full. */
        RUNTIME_FUNCTION *parent = (RUNTIME_FUNCTION *)&ui->codes[(ui->count + 1) & ~1u];
        ui = (struct unwind_info *)(base + parent->UnwindData);
        in_prolog = false;
    }
    if (!mach_frame) {
        ctx->Rip = *(uint64_t *)ctx->Rsp;
        ctx->Rsp += 8;
    }
    return handler;
}

/* Steps *ctx one frame up. Returns 0 when there is nothing to unwind. */
static int unwind_frame(CONTEXT *ctx, ULONG type, DISPATCHER_CONTEXT *dc, int first)
{
    uint64_t base = 0;
    RUNTIME_FUNCTION *fn = RtlLookupFunctionEntry(ctx->Rip, &base, NULL);
    dc->ControlPc = ctx->Rip;
    dc->ImageBase = base;
    dc->FunctionEntry = fn;
    dc->LanguageHandler = NULL;
    dc->HandlerData = NULL;
    if (fn) {
        dc->LanguageHandler = RtlVirtualUnwind(type, base, ctx->Rip, fn, ctx, &dc->HandlerData,
                                               &dc->EstablisherFrame, NULL);
        return 1;
    }
    /* A leaf function has no .pdata: the return address is at [rsp].
     * Only trusted inside a PE image or for the faulting frame itself. */
    if (!base && !first)
        return 0;
    dc->EstablisherFrame = ctx->Rsp;
    ctx->Rip = *(uint64_t *)ctx->Rsp;
    ctx->Rsp += 8;
    return 1;
}

static bool stack_ok(uint64_t old_rsp, uint64_t rsp)
{
    TEB *t = nova_teb();
    if (rsp < old_rsp || rsp & 7)
        return false;
    if (t->Tib.StackBase && (rsp > (uint64_t)t->Tib.StackBase || rsp < (uint64_t)t->Tib.StackLimit))
        return false;
    return true;
}

/* _JUMP_BUFFER of the C runtime's setjmp (x64). */
struct jump_buffer {
    uint64_t Frame, Rbx, Rsp, Rbp, Rsi, Rdi, R12, R13, R14, R15, Rip;
    ULONG MxCsr;
    USHORT FpCsr, Spare;
    M128A Xmm[10];                    /* xmm6..xmm15 */
};
#define STATUS_LONGJUMP 0x80000026u

DLLEXPORT __attribute__((noreturn)) void NTAPI RtlRestoreContext(CONTEXT *ctx, EXCEPTION_RECORD *rec)
{
    CONTEXT copy = *ctx;              /* deepest frame: safe from the writes below Rsp */
    /* longjmp: the registers come from the jump buffer (as on Windows). */
    if (rec && rec->ExceptionCode == STATUS_LONGJUMP && rec->NumberParameters >= 1) {
        struct jump_buffer *j = (struct jump_buffer *)rec->ExceptionInformation[0];
        copy.Rbx = j->Rbx; copy.Rsp = j->Rsp; copy.Rbp = j->Rbp; copy.Rsi = j->Rsi;
        copy.Rdi = j->Rdi; copy.R12 = j->R12; copy.R13 = j->R13; copy.R14 = j->R14;
        copy.R15 = j->R15; copy.Rip = j->Rip;
        *(ULONG *)(copy.FltSave + 24) = j->MxCsr;
        for (int i = 0; i < 10; i++)
            ((M128A *)(copy.FltSave + 0xA0))[6 + i] = j->Xmm[i];
    }
    nova_restore_context(&copy);
    __builtin_unreachable();
}

/* ------------------------------------------------------------ dispatch */

struct veh {
    PVECTORED_EXCEPTION_HANDLER fn;
    struct veh *next;
};
static struct veh *veh_list;
static volatile int veh_lock;
static PTOP_LEVEL_EXCEPTION_FILTER top_filter;

static void lock(volatile int *l)
{
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
        while (*l)
            __builtin_ia32_pause();
}
static void unlock(volatile int *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

DLLEXPORT PVOID NTAPI RtlAddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER fn)
{
    struct veh *v = RtlAllocateHeap(nova_process_heap(), 0, sizeof(*v));
    if (!v)
        return NULL;
    v->fn = fn;
    lock(&veh_lock);
    if (first || !veh_list) {
        v->next = veh_list;
        veh_list = v;
    } else {
        struct veh *t = veh_list;
        while (t->next)
            t = t->next;
        v->next = NULL;
        t->next = v;
    }
    unlock(&veh_lock);
    return v;
}

DLLEXPORT ULONG NTAPI RtlRemoveVectoredExceptionHandler(PVOID handle)
{
    ULONG found = 0;
    lock(&veh_lock);
    for (struct veh **pp = &veh_list; *pp; pp = &(*pp)->next)
        if (*pp == handle) {
            *pp = ((struct veh *)handle)->next;
            found = 1;
            break;
        }
    unlock(&veh_lock);
    if (found)
        RtlFreeHeap(nova_process_heap(), 0, handle);
    return found;
}

DLLEXPORT void NTAPI RtlSetUnhandledExceptionFilter(PTOP_LEVEL_EXCEPTION_FILTER f) { top_filter = f; }

/* Returns true if a handler wants execution to continue with *ctx. */
DLLEXPORT BOOLEAN NTAPI RtlDispatchException(EXCEPTION_RECORD *rec, CONTEXT *ctx)
{
    EXCEPTION_POINTERS ptrs = { rec, ctx };
    /* Vectored handlers (not under the loader's list lock while they run:
     * entries are only freed by RtlRemoveVectoredExceptionHandler). */
    for (struct veh *v = veh_list; v; v = v->next)
        if (v->fn(&ptrs) == EXCEPTION_CONTINUE_EXECUTION)
            return 1;

    CONTEXT walk = *ctx;
    DISPATCHER_CONTEXT dc;
    for (int n = 0; n < MAX_FRAMES; n++) {
        uint64_t old_rsp = walk.Rsp;
        CONTEXT before = walk;
        if (!walk.Rip || !unwind_frame(&walk, UNW_FLAG_EHANDLER, &dc, n == 0))
            break;
        if (dc.LanguageHandler) {
            dc.ContextRecord = &before;
            dc.TargetIp = 0;
            dc.HistoryTable = NULL;
            dc.ScopeIndex = 0;
            EXCEPTION_DISPOSITION d = dc.LanguageHandler(rec, (PVOID)dc.EstablisherFrame, ctx, &dc);
            if (d == ExceptionContinueExecution) {
                if (rec->ExceptionFlags & EXCEPTION_NONCONTINUABLE)
                    break;                           /* not allowed: unhandled */
                return 1;
            }
        }
        if (!stack_ok(old_rsp, walk.Rsp))
            break;
    }
    return 0;
}

/* Unwinds to TargetFrame, running the unwind handlers (__finally, C++
 * destructors) of every frame on the way, then resumes at TargetIp with
 * rax = ReturnValue. TargetFrame == NULL: exit unwind (whole stack). */
DLLEXPORT void NTAPI RtlUnwindEx(PVOID target_frame, PVOID target_ip, EXCEPTION_RECORD *rec,
                                 PVOID retval, CONTEXT *ctx_buf, PVOID history)
{
    CONTEXT local_ctx, *ctx = ctx_buf ? ctx_buf : &local_ctx;
    EXCEPTION_RECORD local_rec;
    RtlCaptureContext(ctx);
    if (!rec) {
        memset(&local_rec, 0, sizeof(local_rec));
        local_rec.ExceptionCode = (ULONG)STATUS_UNWIND;
        local_rec.ExceptionAddress = (PVOID)ctx->Rip;
        rec = &local_rec;
    }
    rec->ExceptionFlags |= EXCEPTION_UNWINDING | (target_frame ? 0 : EXCEPTION_EXIT_UNWIND);

    DISPATCHER_CONTEXT dc;
    for (int n = 0; n < MAX_FRAMES; n++) {
        CONTEXT next = *ctx;
        if (!next.Rip || !unwind_frame(&next, UNW_FLAG_UHANDLER, &dc, 0))
            break;
        if (dc.EstablisherFrame == (uint64_t)target_frame)
            rec->ExceptionFlags |= EXCEPTION_TARGET_UNWIND;
        if (dc.LanguageHandler) {
            dc.ContextRecord = ctx;
            dc.TargetIp = (uint64_t)target_ip;
            dc.HistoryTable = history;
            dc.ScopeIndex = 0;
            dc.LanguageHandler(rec, (PVOID)dc.EstablisherFrame, ctx, &dc);
        }
        if (dc.EstablisherFrame == (uint64_t)target_frame)
            break;                                   /* ctx = the target frame */
        if (!stack_ok(ctx->Rsp, next.Rsp))
            break;
        *ctx = next;
    }
    rec->ExceptionFlags &= ~(EXCEPTION_UNWINDING | EXCEPTION_TARGET_UNWIND);
    if (!target_frame) {
        print("ntdll: exit unwind finished, terminating\n");
        NtTerminateProcess(NtCurrentProcess(), (NTSTATUS)rec->ExceptionCode);
    }
    ctx->Rax = (uint64_t)retval;
    ctx->Rip = (uint64_t)target_ip;
    RtlRestoreContext(ctx, rec);
}

DLLEXPORT void NTAPI RtlUnwind(PVOID target_frame, PVOID target_ip, EXCEPTION_RECORD *rec,
                               PVOID retval)
{
    RtlUnwindEx(target_frame, target_ip, rec, retval, NULL, NULL);
}

static const char *code_name(ULONG code)
{
    switch (code) {
    case (ULONG)STATUS_ACCESS_VIOLATION:       return "access violation";
    case (ULONG)STATUS_INTEGER_DIVIDE_BY_ZERO: return "integer divide by zero";
    case (ULONG)STATUS_ILLEGAL_INSTRUCTION:    return "illegal instruction";
    case (ULONG)STATUS_BREAKPOINT:             return "breakpoint";
    case (ULONG)STATUS_NONCONTINUABLE_EXCEPTION: return "noncontinuable exception";
    default:                                   return "exception";
    }
}

/* No handler took the exception: the top-level filter (kernel32's
 * SetUnhandledExceptionFilter) decides, else the process ends. */
static __attribute__((noreturn)) void unhandled(EXCEPTION_RECORD *rec, CONTEXT *ctx)
{
    EXCEPTION_POINTERS ptrs = { rec, ctx };
    if (top_filter) {
        LONG r = top_filter(&ptrs);
        if (r == EXCEPTION_CONTINUE_EXECUTION)
            RtlRestoreContext(ctx, rec);
        if (r == EXCEPTION_EXECUTE_HANDLER)
            NtTerminateProcess(NtCurrentProcess(), (NTSTATUS)rec->ExceptionCode);
    }
    print("ntdll: unhandled exception ");
    print_hex(rec->ExceptionCode);
    print(" (");
    print(code_name(rec->ExceptionCode));
    print(") at ");
    print_hex((uint64_t)rec->ExceptionAddress);
    if (rec->ExceptionCode == (ULONG)STATUS_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        print(rec->ExceptionInformation[0] == 8 ? ", executing " :
              rec->ExceptionInformation[0] == 1 ? ", writing " : ", reading ");
        print_hex(rec->ExceptionInformation[1]);
    }
    print("\n");
    NtTerminateProcess(NtCurrentProcess(), (NTSTATUS)rec->ExceptionCode);
    __builtin_unreachable();
}

/* Raises a software exception in the caller's context. */
DLLEXPORT void NTAPI RtlRaiseException(EXCEPTION_RECORD *rec)
{
    CONTEXT ctx;
    RtlCaptureContext(&ctx);
    DISPATCHER_CONTEXT dc;
    unwind_frame(&ctx, UNW_FLAG_NHANDLER, &dc, 0);   /* -> our caller */
    if (!rec->ExceptionAddress)
        rec->ExceptionAddress = (PVOID)ctx.Rip;
    if (RtlDispatchException(rec, &ctx))
        RtlRestoreContext(&ctx, rec);
    if (rec->ExceptionFlags & EXCEPTION_NONCONTINUABLE) {
        EXCEPTION_RECORD nc = { (ULONG)STATUS_NONCONTINUABLE_EXCEPTION, EXCEPTION_NONCONTINUABLE,
                                rec, rec->ExceptionAddress, 0, { 0 } };
        unhandled(&nc, &ctx);
    }
    unhandled(rec, &ctx);
}

/* ------------------------------------------------------------ CPU exceptions */

struct mach_frame { uint64_t rip, cs, rflags, rsp, ss; };

/* Called by nova_exc_entry on the faulting thread's stack. */
__attribute__((noreturn)) void nova_exc_dispatch(struct nova_exception *e, CONTEXT *ctx,
                                                 struct mach_frame *mf);
__attribute__((noreturn)) void nova_exc_dispatch(struct nova_exception *e, CONTEXT *ctx,
                                                 struct mach_frame *mf)
{
    /* FltSave was filled by FXSAVE; everything else comes from the kernel. */
    ctx->ContextFlags = 0x10000F;
    ctx->MxCsr = *(ULONG *)(ctx->FltSave + 24);
    ctx->Rax = e->rax; ctx->Rcx = e->rcx; ctx->Rdx = e->rdx; ctx->Rbx = e->rbx;
    ctx->Rsp = e->rsp; ctx->Rbp = e->rbp; ctx->Rsi = e->rsi; ctx->Rdi = e->rdi;
    ctx->R8 = e->r8; ctx->R9 = e->r9; ctx->R10 = e->r10; ctx->R11 = e->r11;
    ctx->R12 = e->r12; ctx->R13 = e->r13; ctx->R14 = e->r14; ctx->R15 = e->r15;
    ctx->Rip = e->rip;
    ctx->EFlags = (ULONG)e->rflags;
    ctx->SegCs = 0x23;
    ctx->SegSs = ctx->SegDs = ctx->SegEs = 0x1b;

    EXCEPTION_RECORD rec;
    memset(&rec, 0, sizeof(rec));
    switch (e->vector) {
    case 0:  rec.ExceptionCode = (ULONG)STATUS_INTEGER_DIVIDE_BY_ZERO; break;
    case 1:  rec.ExceptionCode = (ULONG)STATUS_SINGLE_STEP; break;
    case 3:
        /* int3 traps after the instruction; Windows reports (and resumes
         * at) the int3 itself, so a handler skips it with Rip++. */
        rec.ExceptionCode = (ULONG)STATUS_BREAKPOINT;
        ctx->Rip--;
        rec.NumberParameters = 1;
        break;
    case 4:  rec.ExceptionCode = (ULONG)STATUS_INTEGER_OVERFLOW; break;
    case 5:  rec.ExceptionCode = (ULONG)STATUS_ARRAY_BOUNDS_EXCEEDED; break;
    case 6:
    case 7:  rec.ExceptionCode = (ULONG)STATUS_ILLEGAL_INSTRUCTION; break;
    case 13:                                         /* #GP: Windows reports an AV at -1 */
        rec.ExceptionCode = (ULONG)STATUS_ACCESS_VIOLATION;
        rec.NumberParameters = 2;
        rec.ExceptionInformation[1] = ~0ull;
        break;
    case 14:
        rec.ExceptionCode = (ULONG)STATUS_ACCESS_VIOLATION;
        rec.NumberParameters = 2;
        rec.ExceptionInformation[0] = (e->error_code & 16) ? 8 : (e->error_code & 2) ? 1 : 0;
        rec.ExceptionInformation[1] = e->address;
        break;
    case 16: rec.ExceptionCode = (ULONG)STATUS_FLOAT_INVALID_OPERATION; break;
    case 17: rec.ExceptionCode = (ULONG)STATUS_DATATYPE_MISALIGNMENT; break;
    default: rec.ExceptionCode = (ULONG)STATUS_FLOAT_MULTIPLE_TRAPS; break;   /* #XM */
    }
    rec.ExceptionAddress = (PVOID)ctx->Rip;

    /* Machine frame for the unwinder (see ntdll_asm.S). */
    mf->rip = ctx->Rip;
    mf->cs = 0x23;
    mf->rflags = e->rflags;
    mf->rsp = e->rsp;
    mf->ss = 0x1b;

    if (RtlDispatchException(&rec, ctx))
        RtlRestoreContext(ctx, &rec);
    unhandled(&rec, ctx);
}

/* ------------------------------------------------------------ __C_specific_handler */

struct scope_table {
    ULONG count;
    struct { ULONG begin, end, handler, target; } rec[];
};

/* The language handler of C code with __try/__except/__finally (MSVC and
 * clang emit a scope table as its handler data). */
DLLEXPORT EXCEPTION_DISPOSITION __cdecl __C_specific_handler(EXCEPTION_RECORD *rec, PVOID frame,
                                                             CONTEXT *ctx, DISPATCHER_CONTEXT *dc)
{
    struct scope_table *t = dc->HandlerData;
    uint64_t base = dc->ImageBase;
    uint64_t pc = dc->ControlPc - base;

    if (rec->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)) {
        uint64_t target = dc->TargetIp - base;
        for (ULONG i = dc->ScopeIndex; i < t->count; i++) {
            if (pc < t->rec[i].begin || pc >= t->rec[i].end)
                continue;
            if ((rec->ExceptionFlags & EXCEPTION_TARGET_UNWIND) &&
                target >= t->rec[i].begin && target < t->rec[i].end)
                break;                               /* the target is inside */
            if (!t->rec[i].target) {                 /* __finally */
                dc->ScopeIndex = i + 1;
                ((void (*)(BOOLEAN, PVOID))(base + t->rec[i].handler))(1, frame);
            } else if ((rec->ExceptionFlags & EXCEPTION_TARGET_UNWIND) &&
                       target == t->rec[i].target) {
                break;
            }
        }
        return ExceptionContinueSearch;
    }

    for (ULONG i = dc->ScopeIndex; i < t->count; i++) {
        if (pc < t->rec[i].begin || pc >= t->rec[i].end || !t->rec[i].target)
            continue;
        if (t->rec[i].handler != EXCEPTION_EXECUTE_HANDLER) {
            EXCEPTION_POINTERS ptrs = { rec, ctx };
            LONG r = ((LONG (*)(EXCEPTION_POINTERS *, PVOID))(base + t->rec[i].handler))(&ptrs, frame);
            if (r < 0)
                return ExceptionContinueExecution;
            if (r == 0)
                continue;
        }
        /* __except body: unwind to this frame, resume at the handler with
         * rax = exception code (GetExceptionCode() in the body). */
        RtlUnwindEx(frame, (PVOID)(base + t->rec[i].target), rec,
                    (PVOID)(ULONG_PTR)rec->ExceptionCode, dc->ContextRecord, dc->HistoryTable);
    }
    return ExceptionContinueSearch;
}
