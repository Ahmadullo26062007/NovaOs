/* NovaOS — kernel command line storage and lookup. */
#include <stddef.h>
#include <nova/cmdline.h>
#include <nova/string.h>

static char buf[256];

void cmdline_init(const char *s)
{
    buf[0] = '\0';
    cmdline_append(s);
}

void cmdline_append(const char *s)
{
    size_t len = strlen(buf);
    if (len && len + 1 < sizeof(buf) && *s)
        buf[len++] = ' ';
    while (*s && len + 1 < sizeof(buf))
        buf[len++] = *s++;
    buf[len] = '\0';
}

const char *cmdline_get(void)
{
    return buf;
}

bool cmdline_has(const char *key, const char *value)
{
    size_t klen = strlen(key), vlen = value ? strlen(value) : 0;
    const char *p = buf;
    while (*p) {
        while (*p == ' ')
            p++;
        const char *tok = p;
        while (*p && *p != ' ')
            p++;
        size_t tlen = (size_t)(p - tok);
        if (!value) {
            if (tlen == klen && !memcmp(tok, key, klen))
                return true;
        } else if (tlen == klen + 1 + vlen && !memcmp(tok, key, klen) &&
                   tok[klen] == '=' && !memcmp(tok + klen + 1, value, vlen)) {
            return true;
        }
    }
    return false;
}
