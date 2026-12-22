// NovaOS sysdeps for mlibc.
//
// The NovaOS kernel uses Linux values for errno, open flags, mmap
// protection/flags and seek modes, so the Linux ABI headers (abis/linux)
// are used unchanged. System calls return >= 0 or -errno.
#include <bits/ensure.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/debug.hpp>
#include <nova/syscall.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

extern "C" void __mlibc_thread_entry();

namespace {

long sc(long nr, long a1 = 0, long a2 = 0, long a3 = 0, long a4 = 0) {
	return __nova_syscall(nr, a1, a2, a3, a4);
}

int err(long r) { return r < 0 ? (int)-r : 0; }

// Kernel structures (kernel/include/nova/vfs.h)
struct nova_dirent {
	char name[128];
	uint64_t size;
	uint32_t is_dir;
};

struct nova_stat {
	uint64_t size;
	uint32_t is_dir;
	uint32_t readonly;
};

// Directory streams: the kernel lists directories by (path, index), so
// open directories live here, with handles that cannot clash with fds.
constexpr int kDirBase = 0x10000;
constexpr int kMaxDirs = 32;
struct DirSlot {
	bool used;
	size_t index;
	char path[256];
};
DirSlot dirs[kMaxDirs];

DirSlot *dir_slot(int handle) {
	int i = handle - kDirBase;
	if (i < 0 || i >= kMaxDirs || !dirs[i].used)
		return nullptr;
	return &dirs[i];
}

} // namespace

namespace mlibc {

void Sysdeps<LibcLog>::operator()(const char *message) {
	sc(NOVA_SYS_WRITE, 2, (long)message, (long)strlen(message));
	sc(NOVA_SYS_WRITE, 2, (long)"\n", 1);
}

void Sysdeps<LibcPanic>::operator()() {
	sysdep<LibcLog>("mlibc: panic, terminating the process");
	sc(NOVA_SYS_EXIT, 134);
	__builtin_unreachable();
}

void Sysdeps<Exit>::operator()(int status) {
	sc(NOVA_SYS_EXIT, status);
	__builtin_unreachable();
}

void Sysdeps<ThreadExit>::operator()() {
	sc(NOVA_SYS_THREAD_EXIT, 0);
	__builtin_unreachable();
}

int Sysdeps<TpSet>::operator()(void *pointer) {
	return err(sc(NOVA_SYS_SET_TLS, (long)pointer));
}

pid_t Sysdeps<FutexTid>::operator()() {
	return (pid_t)sc(NOVA_SYS_GETTID);
}

int Sysdeps<FutexWait>::operator()(int *pointer, int expected, const struct timespec *time) {
	long ms = 0;
	if (time) {
		ms = time->tv_sec * 1000 + time->tv_nsec / 1000000;
		if (ms <= 0)
			ms = 1;
	}
	return err(sc(NOVA_SYS_FUTEX, (long)pointer, 0, (long)(unsigned)expected, ms));
}

int Sysdeps<FutexWake>::operator()(int *pointer, bool all) {
	return err(sc(NOVA_SYS_FUTEX, (long)pointer, 1, all ? INT_MAX : 1));
}

int Sysdeps<Clone>::operator()(void *tp, pid_t *pid_out, void *stack) {
	(void)tp;
	long r = sc(NOVA_SYS_THREAD_CREATE, (long)__mlibc_thread_entry, (long)stack, 0);
	if (r < 0)
		return (int)-r;
	*pid_out = (pid_t)r;
	return 0;
}

int Sysdeps<VmMap>::operator()(void *hint, size_t size, int prot, int flags, int fd,
		off_t offset, void **window) {
	(void)offset;
	if (!(flags & MAP_ANONYMOUS) || fd != -1)
		return ENODEV;                       // file mappings: not yet
	long r = sc(NOVA_SYS_MMAP, (long)hint, (long)size, prot, flags);
	if (r < 0)
		return (int)-r;
	*window = (void *)r;
	return 0;
}

int Sysdeps<VmUnmap>::operator()(void *pointer, size_t size) {
	return err(sc(NOVA_SYS_MUNMAP, (long)pointer, (long)size));
}

int Sysdeps<VmProtect>::operator()(void *pointer, size_t size, int prot) {
	return err(sc(NOVA_SYS_MPROTECT, (long)pointer, (long)size, prot));
}

int Sysdeps<AnonAllocate>::operator()(size_t size, void **pointer) {
	return sysdep<VmMap>(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
			-1, 0, pointer);
}

int Sysdeps<AnonFree>::operator()(void *pointer, size_t size) {
	return sysdep<VmUnmap>(pointer, size);
}

int Sysdeps<Open>::operator()(const char *path, int flags, mode_t mode, int *fd) {
	(void)mode;
	long r = sc(NOVA_SYS_OPEN, (long)path, flags & (O_ACCMODE | O_CREAT | O_TRUNC | O_APPEND));
	if (r < 0)
		return (int)-r;
	*fd = (int)r;
	return 0;
}

int Sysdeps<Read>::operator()(int fd, void *buf, size_t count, ssize_t *bytes_read) {
	if (fd == 0) {                           // no console input for programs yet
		*bytes_read = 0;
		return 0;
	}
	long r = sc(NOVA_SYS_READ, fd, (long)buf, (long)count);
	if (r < 0)
		return (int)-r;
	*bytes_read = r;
	return 0;
}

int Sysdeps<Write>::operator()(int fd, const void *buf, size_t count, ssize_t *bytes_written) {
	size_t done = 0;                         // the console takes <= 4096 bytes per call
	while (done < count) {
		size_t chunk = count - done;
		if (fd <= 2 && chunk > 4096)
			chunk = 4096;
		long r = sc(NOVA_SYS_WRITE, fd, (long)((const char *)buf + done), (long)chunk);
		if (r < 0) {
			if (!done)
				return (int)-r;
			break;
		}
		done += (size_t)r;
		if ((size_t)r < chunk)
			break;
	}
	*bytes_written = (ssize_t)done;
	return 0;
}

int Sysdeps<Seek>::operator()(int fd, off_t offset, int whence, off_t *new_offset) {
	if (fd <= 2)
		return ESPIPE;
	long r = sc(NOVA_SYS_SEEK, fd, offset, whence);
	if (r < 0)
		return (int)-r;
	*new_offset = r;
	return 0;
}

int Sysdeps<Close>::operator()(int fd) {
	if (DirSlot *d = dir_slot(fd)) {
		d->used = false;
		return 0;
	}
	if (fd <= 2)
		return 0;
	return err(sc(NOVA_SYS_CLOSE, fd));
}

int Sysdeps<Isatty>::operator()(int fd) {
	return fd <= 2 ? 0 : ENOTTY;             // the console counts as a terminal
}

pid_t Sysdeps<GetPid>::operator()() {
	return (pid_t)sc(NOVA_SYS_GETPID);
}

pid_t Sysdeps<GetTid>::operator()() {
	return (pid_t)sc(NOVA_SYS_GETTID);
}

int Sysdeps<ClockGet>::operator()(int clock, time_t *secs, long *nanos) {
	// No RTC driver yet: both clocks count from boot; REALTIME is offset to
	// 2026-01-01 00:00:00 UTC so dates look plausible.
	uint64_t ms = (uint64_t)sc(NOVA_SYS_UPTIME);
	uint64_t base = clock == CLOCK_REALTIME ? 1767225600ull : 0;
	*secs = (time_t)(base + ms / 1000);
	*nanos = (long)(ms % 1000) * 1000000;
	return 0;
}

int Sysdeps<Sleep>::operator()(clockid_t clockid, time_t *secs, long *nanos) {
	(void)clockid;
	long ms = *secs * 1000 + (*nanos + 999999) / 1000000;
	sc(NOVA_SYS_SLEEP, ms > 0 ? ms : 1);
	*secs = 0;
	*nanos = 0;
	return 0;
}

int Sysdeps<Stat>::operator()(fsfd_target fsfdt, int fd, const char *path, int flags,
		struct stat *st) {
	(void)flags;
	if (fsfdt == fsfd_target::fd || fsfdt == fsfd_target::fd_path) {
		if (fd > 2)
			return ENOSYS;                   // fstat on files: not yet
		memset(st, 0, sizeof(*st));
		st->st_mode = S_IFCHR | 0666;            // the console
		return 0;
	}
	struct nova_stat ns;
	long r = sc(NOVA_SYS_STAT, (long)path, (long)&ns);
	if (r < 0)
		return (int)-r;
	memset(st, 0, sizeof(*st));
	st->st_size = (off_t)ns.size;
	st->st_mode = (ns.is_dir ? S_IFDIR | 0755 : S_IFREG | 0644) & ~(ns.readonly ? 0222 : 0);
	st->st_nlink = 1;
	st->st_blksize = 512;
	st->st_blocks = (blkcnt_t)((ns.size + 511) / 512);
	return 0;
}

int Sysdeps<Mkdir>::operator()(const char *path, mode_t mode) {
	(void)mode;
	return err(sc(NOVA_SYS_MKDIR, (long)path));
}

int Sysdeps<Mkdirat>::operator()(int dirfd, const char *path, mode_t mode) {
	if (path[0] != '/' && dirfd != AT_FDCWD)
		return ENOSYS;
	return sysdep<Mkdir>(path, mode);
}

int Sysdeps<Rmdir>::operator()(const char *path) {
	return err(sc(NOVA_SYS_UNLINK, (long)path));
}

int Sysdeps<Unlinkat>::operator()(int dirfd, const char *path, int flags) {
	(void)flags;
	if (path[0] != '/' && dirfd != AT_FDCWD)
		return ENOSYS;
	return sysdep<Rmdir>(path);
}

int Sysdeps<GetCwd>::operator()(char *buffer, size_t size) {
	if (size < 2)
		return ERANGE;
	buffer[0] = '/';                         // no working directory yet
	buffer[1] = '\0';
	return 0;
}

int Sysdeps<OpenDir>::operator()(const char *path, int *handle) {
	struct nova_stat ns;
	long r = sc(NOVA_SYS_STAT, (long)path, (long)&ns);
	if (r < 0)
		return (int)-r;
	if (!ns.is_dir)
		return ENOTDIR;
	for (int i = 0; i < kMaxDirs; i++) {
		if (!dirs[i].used) {
			size_t n = strlen(path);
			if (n >= sizeof(dirs[i].path))
				return ENAMETOOLONG;
			memcpy(dirs[i].path, path, n + 1);
			dirs[i].index = 0;
			dirs[i].used = true;
			*handle = kDirBase + i;
			return 0;
		}
	}
	return EMFILE;
}

int Sysdeps<ReadEntries>::operator()(int handle, void *buffer, size_t max_size,
		size_t *bytes_read) {
	DirSlot *d = dir_slot(handle);
	if (!d)
		return EBADF;
	size_t used = 0;
	for (;;) {
		struct nova_dirent nd;
		if (sc(NOVA_SYS_READDIR, (long)d->path, (long)d->index, (long)&nd) < 0)
			break;                           // -ENOENT: end of the directory
		size_t namelen = strlen(nd.name);
		size_t reclen = (offsetof(struct dirent, d_name) + namelen + 1 + 7) & ~size_t(7);
		if (used + reclen > max_size)
			break;
		auto *ent = reinterpret_cast<struct dirent *>(static_cast<char *>(buffer) + used);
		ent->d_ino = d->index + 1;
		ent->d_off = (off_t)(d->index + 1);
		ent->d_reclen = (unsigned short)reclen;
		ent->d_type = nd.is_dir ? DT_DIR : DT_REG;
		memcpy(ent->d_name, nd.name, namelen + 1);
		used += reclen;
		d->index++;
	}
	*bytes_read = used;
	return 0;
}

} // namespace mlibc
