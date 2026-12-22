/* NovaOS SDK — userspace API (Phase 5).
 *
 * Programs are static ELF64 executables linked at 0x400000 with
 * userspace/user.ld. x87 and SSE/SSE2 floating point are available (the
 * kernel saves them per thread); AVX is not enabled.
 */
#ifndef NOVA_USER_H
#define NOVA_USER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Keep in sync with kernel/include/nova/syscall.h */
#define SYS_EXIT     0
#define SYS_WRITE    1
#define SYS_GETPID   2
#define SYS_YIELD    3
#define SYS_SLEEP    4
#define SYS_UPTIME   5
#define SYS_MAP      6
#define SYS_WIN_CREATE  7
#define SYS_WIN_PRESENT 8
#define SYS_WIN_EVENT   9
#define SYS_WIN_DESTROY 10
#define SYS_AUDIO_PLAY  11
#define SYS_FILE_READ   12
#define SYS_PROTECT     13
#define SYS_GETARG      14
#define SYS_OPEN        15
#define SYS_READ        16
#define SYS_CLOSE       17
#define SYS_SEEK        18
#define SYS_READDIR     19
#define SYS_STAT        20
#define SYS_MKDIR       21
#define SYS_UNLINK      22
#define SYS_MMAP        23
#define SYS_MUNMAP      24
#define SYS_MPROTECT    25
#define SYS_THREAD_CREATE 26
#define SYS_THREAD_EXIT 27
#define SYS_FUTEX       28
#define SYS_SET_TLS     29
#define SYS_GETTID      30
#define SYS_GETCPU      31
#define SYS_SET_GS      32
#define SYS_SET_EXC_HANDLER 33

#define PROT_WRITE 1
#define PROT_EXEC  2

#define E_NOENT  2
#define E_IO     5
#define E_INTR   4
#define E_BADF   9
#define E_AGAIN  11
#define E_NOMEM  12
#define E_FAULT  14
#define E_EXIST  17
#define E_NODEV  19
#define E_NOTDIR 20
#define E_ISDIR  21
#define E_INVAL  22
#define E_MFILE  24
#define E_NOSPC  28
#define E_ROFS   30
#define E_NOSYS  38
#define E_NOTEMPTY 39
#define E_TIMEDOUT 110

static inline long nova_syscall(long nr, long a1, long a2, long a3)
{
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline long nova_syscall6(long nr, long a1, long a2, long a3, long a4,
                                 long a5, long a6)
{
    long ret;
    register long r10 __asm__("r10") = a4;
    register long r8 __asm__("r8") = a5;
    register long r9 __asm__("r9") = a6;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(nr), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}

__attribute__((noreturn)) void exit(int code);
long write(int fd, const void *buf, size_t len);
int getpid(void);
void yield(void);
void sleep_ms(uint64_t ms);
uint64_t uptime_ms(void);

int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int puts(const char *s);
size_t strlen(const char *s);
void *memset(void *dst, int c, size_t n);
void *memcpy(void *restrict dst, const void *restrict src, size_t n);

/* ---- files (VFS) ---- */
#define O_RDONLY  0x0
#define O_WRONLY  0x1
#define O_RDWR    0x2
#define O_CREAT   0x40
#define O_TRUNC   0x200
#define O_APPEND  0x400
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

struct nova_dirent {
    char     name[128];
    uint64_t size;
    uint32_t is_dir;
};

struct nova_stat {
    uint64_t size;
    uint32_t is_dir;
    uint32_t readonly;
};

/* Paths are absolute: "/apps/...", "/disk0/...". Errors are -errno. */
int  open(const char *path, int flags);
long read(int fd, void *buf, size_t len);
int  close(int fd);
long seek(int fd, long offset, int whence);
/* index-th entry of a directory: 0 = ok, -E_NOENT = no more entries. */
int  readdir(const char *path, size_t index, struct nova_dirent *out);
int  stat(const char *path, struct nova_stat *out);
int  mkdir(const char *path);
int  unlink(const char *path);

/* ---- files and arguments ---- */
/* Reads up to `size` bytes of a file from /boot/apps; returns its total
 * size (call with size 0 to query) or -errno. */
long nova_file_read(const char *name, void *buf, size_t size);
/* Argument string given to "run <program> <argument>". */
long nova_getarg(char *buf, size_t size);
/* Page permissions: 0 = read-only, PROT_WRITE, PROT_EXEC (never both). */
long nova_protect(void *addr, size_t len, int prot);

/* ---- virtual memory (anonymous mappings) ---- */
#define PROT_NONE  0
#define PROT_READ  1
/* PROT_WRITE / PROT_EXEC values below are shared with nova_protect(). */
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void *)-1)
#define PAGE_SIZE 4096

/* prot uses PROT_READ (1) | MPROT_WRITE (2) | MPROT_EXEC (4); PROT_NONE = 0.
 * W and X together are refused (W^X). */
#define MPROT_WRITE 2
#define MPROT_EXEC  4
void *mmap(void *addr, size_t len, int prot, int flags);
int munmap(void *addr, size_t len);
int mprotect(void *addr, size_t len, int prot);

/* ---- threads, futex, TLS ---- */
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
/* WAIT: sleep while *addr == val (timeout_ms 0 = forever) -> 0, -E_AGAIN,
 * -E_TIMEDOUT. WAKE: wake up to val waiters -> count. */
long futex(volatile uint32_t *addr, int op, uint32_t val, uint64_t timeout_ms);
int gettid(void);
int getcpu(void);           /* CPU the caller is running on (informative) */
__attribute__((noreturn)) void thread_exit(int code);

typedef struct nova_thread {
    volatile uint32_t done;
    int result;
    int tid;
    int (*fn)(void *);
    void *arg;
    void *stack;              /* mapping incl. the guard page */
    size_t stack_size;
} nova_thread;

/* 64 KiB stack with a PROT_NONE guard page below it. 0 or -errno. */
int nova_thread_create(nova_thread *t, int (*fn)(void *), void *arg);
/* Waits for the thread to finish; returns fn's result. */
int nova_thread_join(nova_thread *t);

typedef struct { volatile uint32_t state; } nova_mutex;   /* zero = unlocked */
void nova_mutex_lock(nova_mutex *m);
void nova_mutex_unlock(nova_mutex *m);

/* Thread-local storage: FS base. By convention the first word of a TLS
 * block points to itself, so nova_tls() can read it from %fs:0. */
int nova_set_tls(void *block);
static inline void *nova_tls(void)
{
    void *p;
    __asm__ volatile("mov %%fs:0, %0" : "=r"(p));
    return p;
}

/* ---- memory ---- */
void *nova_map(size_t bytes);        /* zeroed pages from the kernel */
void *malloc(size_t bytes);          /* bump allocator on top of nova_map */
void free(void *p);                  /* no-op for now */

/* ---- random numbers (xorshift) ---- */
void nova_srand(uint32_t seed);
uint32_t nova_rand(void);

/* ---- windows and graphics ---- */
#define NOVA_RGB(r, g, b) ((uint32_t)(((r) << 16) | ((g) << 8) | (b)))

#define EV_KEY        1   /* data = character */
#define EV_MOUSE_MOVE 2   /* x, y in the window, data = buttons */
#define EV_MOUSE_DOWN 3
#define EV_MOUSE_UP   4
#define EV_CLOSE      5   /* close button pressed: exit or destroy */

struct nova_event {
    uint32_t type;
    int32_t  x, y;
    uint32_t data;
};

typedef struct {
    int handle;
    int w, h;
    uint32_t *px;        /* w*h pixels, 0x00RRGGBB */
} nova_window;

/* Opens a window with a w*h client area. 0 on success, -errno otherwise
 * (-E_NODEV in text mode). */
int nova_window_open(nova_window *win, int w, int h, const char *title);
/* Shows the current contents of win->px. */
int nova_window_present(nova_window *win);
/* Non-blocking: 1 = event stored, 0 = none, < 0 = error. */
int nova_window_event(nova_window *win, struct nova_event *ev);
void nova_window_close(nova_window *win);

void nova_clear(nova_window *win, uint32_t color);
void nova_fill_rect(nova_window *win, int x, int y, int w, int h, uint32_t color);
void nova_draw_text(nova_window *win, int x, int y, const char *s,
                    uint32_t color, int scale);
int nova_text_width(const char *s, int scale);

/* ---- audio: signed 16-bit stereo, 48000 Hz ---- */
#define NOVA_AUDIO_RATE 48000
/* Plays interleaved L/R frames (replaces what is playing). Returns frames
 * queued (max ~2.7 s) or -E_NODEV. */
long nova_audio_play(const int16_t *samples, size_t frames);
/* Writes a sine tone into out[0 .. frames*2) (stereo); returns frames. */
size_t nova_tone(int16_t *out, uint32_t freq_hz, uint32_t ms, int volume);
/* Convenience: generate and play one tone. */
long nova_play_tone(uint32_t freq_hz, uint32_t ms);

#endif
