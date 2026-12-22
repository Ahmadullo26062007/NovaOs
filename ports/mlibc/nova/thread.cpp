// NovaOS sysdeps — pthread support (thread start and stacks).
#include <sys/mman.h>
#include <errno.h>
#include <bits/ensure.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/tcb.hpp>
#include <mlibc/thread.hpp>

extern "C" void __mlibc_thread_trampoline(void *(*fn)(void *), void *tp, void *arg) {
	if (mlibc::sysdep<TpSet>(tp))
		__ensure(!"failed to set tp for new thread");
	auto tcb = mlibc::tp_to_tcb(tp);
	// The creator stores our tid into the TCB after Clone returns.
	while (__atomic_load_n(&tcb->tid, __ATOMIC_RELAXED) == 0)
		mlibc::sysdep<FutexWait>(&tcb->tid, 0, nullptr);
	__atomic_fetch_or(&tcb->cancelBits, tcbCancelEnableBit, __ATOMIC_RELAXED);
	tcb->invokeThreadFunc(reinterpret_cast<void *>(fn), arg);
	mlibc::thread_exit(tcb->returnValue);
}

namespace mlibc {

static constexpr size_t kDefaultStack = 0x100000;   // 1 MiB
static constexpr size_t kGuard = 0x1000;

int Sysdeps<PrepareStack>::operator()(void **stack, void *entry, void *arg, void *tp,
		size_t *stack_size, size_t *guard_size, void **stack_base) {
	*stack_size = *stack_size ? *stack_size : kDefaultStack;
	if (!*stack) {
		*guard_size = kGuard;
		void *m = mmap(nullptr, *stack_size + kGuard, PROT_READ | PROT_WRITE,
				MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
		if (m == MAP_FAILED)
			return errno;
		mprotect(m, kGuard, PROT_NONE);          // overflow -> fault, not corruption
		*stack_base = m;
		*stack = static_cast<char *>(m) + kGuard + *stack_size;
	} else {
		*guard_size = 0;
		*stack_base = *stack;
		*stack = static_cast<char *>(*stack) + *stack_size;
	}
	void **it = static_cast<void **>(*stack);
	*--it = arg;
	*--it = tp;
	*--it = entry;
	*stack = it;
	return 0;
}

} // namespace mlibc
