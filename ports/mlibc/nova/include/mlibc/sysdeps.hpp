#pragma once

#include <mlibc/sysdep-signatures.hpp>

namespace mlibc {

// System calls NovaOS implements (see ports/mlibc/nova/generic.cpp).
struct NovaSysdepTags :
	LibcPanic, LibcLog, Exit, ThreadExit,
	TpSet, FutexWait, FutexWake, FutexTid, Clone, PrepareStack,
	AnonAllocate, AnonFree, VmMap, VmUnmap, VmProtect,
	Open, Read, Write, Seek, Close, Isatty, Stat,
	OpenDir, ReadEntries, Mkdir, Mkdirat, Rmdir, Unlinkat, GetCwd,
	ClockGet, Sleep, GetPid, GetTid
{};

template<typename Tag>
using Sysdeps = SysdepOf<NovaSysdepTags, Tag>;

struct SysdepTraits {
	static constexpr bool usesRtNetlink = false;
};

} // namespace mlibc
