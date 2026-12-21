/* NovaOS — compiler helper macros. */
#ifndef NOVA_COMPILER_H
#define NOVA_COMPILER_H

#define NOVA_NORETURN   __attribute__((noreturn))
#define NOVA_UNUSED     __attribute__((unused))
#define NOVA_USED       __attribute__((used))
#define NOVA_PACKED     __attribute__((packed))
#define NOVA_SECTION(s) __attribute__((section(s)))
#define NOVA_PRINTF(fmt_idx, arg_idx) \
    __attribute__((format(printf, fmt_idx, arg_idx)))

#define NOVA_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#define likely(x)   __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

#endif
