/* NovaOS — console input for the foreground program (see nova/conin.h).
 *
 * Typed keys go into a queue of 16-bit key codes. In line mode they are
 * first collected in an edit line (echoed, Backspace removes the last
 * character) and moved to the queue as characters when Enter is pressed;
 * in raw mode every key is queued as it is. Readers block on a sequence
 * number that changes with every queued key, end of file or detach.
 */
#include <nova/conin.h>
#include <nova/keyboard.h>
#include <nova/kprintf.h>
#include <nova/process.h>
#include <nova/sched.h>
#include <nova/spinlock.h>

#define QUEUE_SIZE 1024
#define EDIT_SIZE  256
#define WAIT_KEY2  0x434f4e494eull               /* "CONIN" */

static spinlock_t lock = SPINLOCK_INIT;
static uint32_t fg_pid;                          /* 0: the shell has the keyboard */
static uint32_t mode = CONIN_DEFAULT;
static uint16_t queue[QUEUE_SIZE];
static size_t q_head, q_count;
static char edit[EDIT_SIZE];
static size_t edit_len;
static bool eof_pending;                         /* Ctrl+D on an empty line */
static uint32_t detaches;                        /* foreground processes gone */
static volatile uint32_t seq;                    /* changes with every event */

static void wake_all(void)
{
    sched_wake((uint64_t)&seq, WAIT_KEY2, 1 << 30);
}

/* lock held */
static void reset_locked(void)
{
    q_head = q_count = 0;
    edit_len = 0;
    eof_pending = false;
    mode = CONIN_DEFAULT;
}

/* lock held; false when the queue is full (the key is dropped) */
static bool push_locked(uint16_t key)
{
    if (q_count == QUEUE_SIZE)
        return false;
    queue[(q_head + q_count) % QUEUE_SIZE] = key;
    q_count++;
    return true;
}

static uint16_t pop_locked(void)
{
    uint16_t k = queue[q_head];
    q_head = (q_head + 1) % QUEUE_SIZE;
    q_count--;
    return k;
}

void conin_attach(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&lock);
    fg_pid = pid;
    reset_locked();
    seq++;
    spin_unlock_irqrestore(&lock, f);
}

bool conin_active(void)
{
    return __atomic_load_n(&fg_pid, __ATOMIC_ACQUIRE) != 0;
}

void conin_process_gone(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&lock);
    bool was_fg = pid && pid == fg_pid;
    if (was_fg) {
        fg_pid = 0;
        reset_locked();
        detaches++;
        seq++;
    }
    spin_unlock_irqrestore(&lock, f);
    if (was_fg)
        wake_all();
}

uint32_t conin_wait_detached(uint32_t seen)
{
    uint64_t f = spin_lock_irqsave(&lock);
    while (detaches == seen) {
        uint32_t s = seq;
        spin_unlock_irqrestore(&lock, f);
        sched_kwait((uint64_t)&seq, WAIT_KEY2, &seq, s, 0);
        f = spin_lock_irqsave(&lock);
    }
    seen = detaches;
    spin_unlock_irqrestore(&lock, f);
    return seen;
}

/* A typed key. Echo is printed after the lock is dropped. */
void conin_key(uint16_t key)
{
    char echo[8];
    size_t ne = 0;
    uint32_t kill_pid = 0;
    bool changed = false;
    char c = (char)(key & 0xFF);
    bool ctrl = key & KEYMOD_CTRL, alt = key & KEYMOD_ALT;

    uint64_t f = spin_lock_irqsave(&lock);
    if (!fg_pid) {
        spin_unlock_irqrestore(&lock, f);
        return;
    }
    if (ctrl && !alt && (c == 'c' || c == 'C')) {
        kill_pid = fg_pid;                       /* processed input: Ctrl+C */
        echo[ne++] = '^';
        echo[ne++] = 'C';
        echo[ne++] = '\n';
    } else if (!(mode & CONIN_LINE)) {
        changed = push_locked(key);
    } else if (ctrl && !alt && (c == 'd' || c == 'D')) {
        if (edit_len) {                          /* ends the line without '\n' */
            for (size_t i = 0; i < edit_len; i++)
                push_locked((uint8_t)edit[i]);
            edit_len = 0;
        } else {
            eof_pending = true;
        }
        changed = true;
    } else if (ctrl && !alt && (c == 'z' || c == 'Z')) {
        if (edit_len < EDIT_SIZE - 1) {
            edit[edit_len++] = 0x1A;
            if (mode & CONIN_ECHO) {
                echo[ne++] = '^';
                echo[ne++] = 'Z';
            }
        }
    } else if (ctrl || alt) {
        /* other shortcuts mean nothing to a cooked line */
    } else if (c == '\n') {
        if (q_count + edit_len + 1 <= QUEUE_SIZE) {
            for (size_t i = 0; i < edit_len; i++)
                push_locked((uint8_t)edit[i]);
            push_locked('\n');
            edit_len = 0;
            changed = true;
            if (mode & CONIN_ECHO)
                echo[ne++] = '\n';
        }
    } else if (c == '\b') {
        if (edit_len) {
            bool was_ctrl_z = edit[--edit_len] == 0x1A;
            if (mode & CONIN_ECHO) {
                echo[ne++] = '\b';
                if (was_ctrl_z)
                    echo[ne++] = '\b';           /* "^Z" is two cells */
            }
        }
    } else if ((c >= ' ' && c < 0x7F) || c == '\t') {
        if (edit_len < EDIT_SIZE - 1) {
            edit[edit_len++] = c;
            if (mode & CONIN_ECHO)
                echo[ne++] = c;
        }
    }
    if (changed)
        seq++;
    spin_unlock_irqrestore(&lock, f);

    if (ne)
        kprintf("%.*s", (int)ne, echo);
    if (changed)
        wake_all();
    if (kill_pid)
        process_kill(kill_pid);
}

/* Byte for a queued key in a byte stream, or -1 for keys without one
 * (arrows, function keys, Alt shortcuts). Ctrl+letter is the control code. */
static int key_byte(uint16_t key)
{
    unsigned c = key & 0xFF;
    if (key & KEYMOD_ALT)
        return -1;
    if (key & KEYMOD_CTRL) {
        if (c >= 'a' && c <= 'z')
            return (int)(c - 'a' + 1);
        if (c >= 'A' && c <= 'Z')
            return (int)(c - 'A' + 1);
        return -1;
    }
    return c >= 0x80 ? -1 : (int)c;
}

/* Blocks until `ready` holds for the caller. Called and returns with the
 * lock held (flags in *f); false if the caller is no longer foreground,
 * -4 in *err if the thread is being killed. */
static bool wait_locked(uint32_t pid, uint64_t *f, bool (*ready)(void), int *err)
{
    *err = 0;
    for (;;) {
        if (pid != fg_pid)
            return false;
        if (ready())
            return true;
        uint32_t s = seq;
        spin_unlock_irqrestore(&lock, *f);
        int r = sched_kwait((uint64_t)&seq, WAIT_KEY2, &seq, s, 0);
        *f = spin_lock_irqsave(&lock);
        if (r == -4) {
            *err = -4;
            return false;
        }
    }
}

static bool bytes_ready(void)
{
    return q_count || eof_pending;
}

static bool keys_ready(void)
{
    return q_count != 0;
}

int64_t conin_read(uint32_t pid, char *buf, size_t len)
{
    if (!len)
        return 0;
    int err;
    uint64_t f = spin_lock_irqsave(&lock);
    size_t n = 0;
    while (n == 0) {
        if (!wait_locked(pid, &f, bytes_ready, &err)) {
            spin_unlock_irqrestore(&lock, f);
            return err;
        }
        if (!q_count) {                          /* Ctrl+D: one end of file */
            eof_pending = false;
            break;
        }
        bool line = mode & CONIN_LINE;
        while (q_count && n < len) {
            int b = key_byte(pop_locked());
            if (b < 0)
                continue;
            buf[n++] = (char)b;
            if (line && b == '\n')
                break;                           /* at most one line per read */
        }
    }
    spin_unlock_irqrestore(&lock, f);
    return (int64_t)n;
}

int64_t conin_read_keys(uint32_t pid, uint16_t *keys, size_t n, bool wait, bool peek)
{
    int err = 0;
    uint64_t f = spin_lock_irqsave(&lock);
    if (wait && !wait_locked(pid, &f, keys_ready, &err)) {
        spin_unlock_irqrestore(&lock, f);
        return err;
    }
    size_t got = 0;
    if (pid == fg_pid) {
        for (; got < n && got < q_count; got++)
            keys[got] = queue[(q_head + got) % QUEUE_SIZE];
        if (!peek)
            for (size_t i = 0; i < got; i++)
                pop_locked();
    }
    spin_unlock_irqrestore(&lock, f);
    return (int64_t)got;
}

int64_t conin_pending(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&lock);
    int64_t n = pid == fg_pid ? (int64_t)q_count : 0;
    spin_unlock_irqrestore(&lock, f);
    return n;
}

int64_t conin_get_mode(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&lock);
    int64_t m = pid == fg_pid ? (int64_t)mode : CONIN_DEFAULT;
    spin_unlock_irqrestore(&lock, f);
    return m;
}

/* Only the foreground process changes the mode; for others it is a no-op. */
int64_t conin_set_mode(uint32_t pid, uint32_t m)
{
    if (m & ~(uint32_t)(CONIN_LINE | CONIN_ECHO))
        return -22;
    uint64_t f = spin_lock_irqsave(&lock);
    if (pid == fg_pid) {
        mode = m;
        /* Leaving line mode: what was typed so far becomes raw input. */
        if (!(m & CONIN_LINE)) {
            for (size_t i = 0; i < edit_len; i++)
                push_locked((uint8_t)edit[i]);
            edit_len = 0;
        }
        seq++;
    }
    spin_unlock_irqrestore(&lock, f);
    return 0;
}

void conin_flush(uint32_t pid)
{
    uint64_t f = spin_lock_irqsave(&lock);
    if (pid == fg_pid) {
        q_head = q_count = 0;
        edit_len = 0;
        eof_pending = false;
    }
    spin_unlock_irqrestore(&lock, f);
}
