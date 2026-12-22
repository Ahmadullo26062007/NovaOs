.section .text
.global __mlibc_thread_entry
__mlibc_thread_entry:
	pop %rdi
	pop %rsi
	pop %rdx
	call __mlibc_thread_trampoline
	ud2
.section .note.GNU-stack,"",%progbits
