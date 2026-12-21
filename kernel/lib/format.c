/* NovaOS — minimal printf-style formatter (see nova/format.h). */
#include <stdbool.h>
#include <stdint.h>
#include <nova/format.h>

struct fmt_state {
    format_putc_fn out;
    void *ctx;
    int count;
};

static void emit(struct fmt_state *st, char c)
{
    st->out(c, st->ctx);
    st->count++;
}

static void emit_padding(struct fmt_state *st, int n, char pad)
{
    while (n-- > 0)
        emit(st, pad);
}

static void emit_string(struct fmt_state *st, const char *s, int width,
                        bool left, int precision)
{
    int len = 0;
    while (s[len] && (precision < 0 || len < precision))
        len++;
    if (!left)
        emit_padding(st, width - len, ' ');
    for (int i = 0; i < len; i++)
        emit(st, s[i]);
    if (left)
        emit_padding(st, width - len, ' ');
}

static void emit_number(struct fmt_state *st, uint64_t value, bool negative,
                        unsigned base, bool upper, int width, bool left,
                        bool zero, const char *prefix)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char buf[24];
    int len = 0;

    do {
        buf[len++] = digits[value % base];
        value /= base;
    } while (value);

    int prefix_len = 0;
    while (prefix && prefix[prefix_len])
        prefix_len++;
    int total = len + prefix_len + (negative ? 1 : 0);

    if (!left && !zero)
        emit_padding(st, width - total, ' ');
    if (negative)
        emit(st, '-');
    for (int i = 0; i < prefix_len; i++)
        emit(st, prefix[i]);
    if (!left && zero)
        emit_padding(st, width - total, '0');
    while (len)
        emit(st, buf[--len]);
    if (left)
        emit_padding(st, width - total, ' ');
}

int format_v(format_putc_fn out, void *ctx, const char *fmt, va_list ap)
{
    struct fmt_state st = { .out = out, .ctx = ctx, .count = 0 };

    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            emit(&st, *fmt);
            continue;
        }
        fmt++;

        bool left = false, zero = false, alt = false;
        for (;; fmt++) {
            if (*fmt == '-')
                left = true;
            else if (*fmt == '#')
                alt = true;
            else if (*fmt == '0')
                zero = true;
            else
                break;
        }

        int width = 0;
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                left = true;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9')
                width = width * 10 + (*fmt++ - '0');
        }

        int precision = -1;   /* only honoured by %s */
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            if (*fmt == '*') {
                precision = va_arg(ap, int);
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9')
                    precision = precision * 10 + (*fmt++ - '0');
            }
        }

        int lng = 0;   /* 0 = int, 1 = long, 2 = long long, 3 = size_t */
        if (*fmt == 'l') {
            lng = 1;
            fmt++;
            if (*fmt == 'l') {
                lng = 2;
                fmt++;
            }
        } else if (*fmt == 'z') {
            lng = 3;
            fmt++;
        }

        switch (*fmt) {
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left)
                emit_padding(&st, width - 1, ' ');
            emit(&st, c);
            if (left)
                emit_padding(&st, width - 1, ' ');
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            emit_string(&st, s ? s : "(null)", width, left, precision);
            break;
        }
        case 'd':
        case 'i': {
            int64_t v;
            if (lng == 1)
                v = va_arg(ap, long);
            else if (lng == 2)
                v = va_arg(ap, long long);
            else if (lng == 3)
                v = (int64_t)va_arg(ap, size_t);
            else
                v = va_arg(ap, int);
            bool neg = v < 0;
            uint64_t mag = neg ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
            emit_number(&st, mag, neg, 10, false, width, left, zero, NULL);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            uint64_t v;
            if (lng == 1)
                v = va_arg(ap, unsigned long);
            else if (lng == 2)
                v = va_arg(ap, unsigned long long);
            else if (lng == 3)
                v = va_arg(ap, size_t);
            else
                v = va_arg(ap, unsigned int);
            unsigned base = *fmt == 'u' ? 10 : 16;
            emit_number(&st, v, false, base, *fmt == 'X', width, left, zero,
                        (alt && base == 16) ? "0x" : NULL);
            break;
        }
        case 'p': {
            uintptr_t v = (uintptr_t)va_arg(ap, void *);
            emit_number(&st, v, false, 16, false, 16 + 2, false, true, "0x");
            break;
        }
        case '%':
            emit(&st, '%');
            break;
        case '\0':
            /* Lone '%' at the end of the format string. */
            return st.count;
        default:
            /* Unknown conversion: print it verbatim so the bug is visible. */
            emit(&st, '%');
            emit(&st, *fmt);
            break;
        }
    }
    return st.count;
}

struct buf_ctx {
    char *buf;
    size_t size;
    size_t pos;
};

static void buf_putc(char c, void *ctx)
{
    struct buf_ctx *b = ctx;
    if (b->pos + 1 < b->size)
        b->buf[b->pos] = c;
    b->pos++;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct buf_ctx b = { .buf = buf, .size = size, .pos = 0 };
    int n = format_v(buf_putc, &b, fmt, ap);
    if (size > 0)
        buf[b.pos < size ? b.pos : size - 1] = '\0';
    return n;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
