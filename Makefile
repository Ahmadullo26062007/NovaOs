# NovaOS — top-level build
#
#   make            build the kernel ELF        (build/novaos.elf)
#   make iso        build a hybrid BIOS/UEFI ISO (build/novaos.iso)
#   make run        boot the ISO in QEMU (BIOS)
#   make run-uefi   boot the ISO in QEMU (UEFI / OVMF)
#   make test       headless boot test (BIOS + UEFI), checks serial output
#                   and saves screenshots to build/test/
#   make deps       fetch Limine binaries + limine.h into third_party/
#   make clean      remove build/       make distclean  also third_party/
#
# Options:
#   TOOLCHAIN=llvm  (default) clang + ld.lld
#   TOOLCHAIN=gnu   gcc + GNU ld (fallback, no cross toolchain needed)
#   KTEST=<name>    build a kernel that runs a fault test after boot:
#                   panic, int3, divzero, pagefault, wx, nx, ud

.SUFFIXES:
.DEFAULT_GOAL := all
# Keep intermediate objects/import libraries (no needless rebuilds).
.SECONDARY:
SHELL := /bin/bash

# ----------------------------------------------------------------- toolchain
TOOLCHAIN ?= llvm

# V=1 shows full compiler command lines.
ifeq ($(V),1)
  Q :=
else
  Q := @
endif

ifeq ($(TOOLCHAIN),llvm)
  CC := clang
  LD := ld.lld
  TARGET_FLAGS := --target=x86_64-unknown-none-elf
else ifeq ($(TOOLCHAIN),gnu)
  CC := gcc
  LD := ld
  TARGET_FLAGS :=
else
  $(error TOOLCHAIN must be 'llvm' or 'gnu')
endif

NASM    ?= nasm
XORRISO ?= xorriso
QEMU    ?= qemu-system-x86_64

# ----------------------------------------------------------------- paths
# Every build variant (toolchain, KTEST) gets its own objects, kernel and ISO,
# so switching variants never leaves a stale kernel behind.
BUILD_DIR   := build
VARIANT     := $(if $(filter gnu,$(TOOLCHAIN)),-gnu)$(if $(KTEST),-ktest-$(KTEST))
OBJ_DIR     := $(BUILD_DIR)/obj-$(TOOLCHAIN)$(if $(KTEST),-ktest-$(KTEST))
ISO_ROOT    := $(BUILD_DIR)/iso_root$(VARIANT)
KERNEL      := $(BUILD_DIR)/novaos$(VARIANT).elf
ISO         := $(BUILD_DIR)/novaos$(VARIANT).iso

THIRD_PARTY := third_party
LIMINE_DIR  := $(THIRD_PARTY)/limine
LIMINE_PROTO_DIR := $(THIRD_PARTY)/limine-protocol
LIMINE_TOOL := $(LIMINE_DIR)/limine
LIMINE_H    := $(LIMINE_PROTO_DIR)/include/limine.h

# Pinned upstream sources (Limine moved back to GitHub in 2026).
LIMINE_URL         := https://github.com/limine-bootloader/limine.git
LIMINE_BRANCH      := v11.x-binary
LIMINE_PROTO_URL   := https://github.com/limine-bootloader/limine-protocol.git

LINKER_SCRIPT := kernel/arch/x86_64/linker.ld

# ----------------------------------------------------------------- flags
CFLAGS := $(TARGET_FLAGS) \
    -std=gnu11 -O2 -g -pipe \
    -Wall -Wextra -Werror -Wno-unused-parameter \
    -ffreestanding -fno-builtin -nostdinc \
    -fno-stack-protector -fno-stack-check \
    -fno-PIC -fno-pie -fno-lto \
    -fno-omit-frame-pointer \
    -ffunction-sections -fdata-sections \
    -m64 -march=x86-64 -mabi=sysv \
    -mno-80387 -mno-mmx -mno-sse -mno-sse2 -mno-red-zone \
    -mcmodel=kernel

# Freestanding headers (stdint.h, stddef.h, ...) come from the compiler,
# never from the host's /usr/include.
ifeq ($(TOOLCHAIN),llvm)
  CC_INCLUDE := $(shell $(CC) -print-resource-dir 2>/dev/null)/include
else
  CC_INCLUDE := $(shell $(CC) -print-file-name=include 2>/dev/null)
endif

CPPFLAGS := -I kernel/include -I $(LIMINE_PROTO_DIR)/include \
            -isystem $(CC_INCLUDE) -MMD -MP
ifneq ($(KTEST),)
  CPPFLAGS += -DNOVA_KTEST='"$(KTEST)"'
endif

LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 \
           --gc-sections --build-id=none -T $(LINKER_SCRIPT)

NASMFLAGS := -f elf64 -g -F dwarf -Wall

# ----------------------------------------------------------------- sources
C_SRCS   := $(shell find kernel -name '*.c' | sort)
ASM_SRCS := $(shell find kernel -name '*.asm' | sort)
OBJS := $(C_SRCS:%.c=$(OBJ_DIR)/%.c.o) $(ASM_SRCS:%.asm=$(OBJ_DIR)/%.asm.o)
DEPS := $(OBJS:.o=.d)

# ----------------------------------------------------------------- userspace
# User programs: userspace/apps/<name>.c -> build/apps/<name>.elf, linked
# with the SDK (crt0 + libnova + the kernel's freestanding formatter).
USER_OBJ_DIR := $(OBJ_DIR)/user
USER_CFLAGS := $(TARGET_FLAGS) -std=gnu11 -O2 -g -pipe \
    -Wall -Wextra -Werror -Wno-unused-parameter \
    -ffreestanding -fno-builtin -nostdinc -isystem $(CC_INCLUDE) \
    -fno-stack-protector -fno-PIC -fno-pie -fno-lto \
    -m64 -march=x86-64 \
    -I userspace/include -I kernel/include -MMD -MP
USER_LIB_OBJS := $(USER_OBJ_DIR)/crt0.asm.o $(USER_OBJ_DIR)/libnova.c.o \
                 $(USER_OBJ_DIR)/gfx.c.o $(USER_OBJ_DIR)/audio.c.o \
                 $(USER_OBJ_DIR)/thread.c.o \
                 $(USER_OBJ_DIR)/format.c.o \
                 $(USER_OBJ_DIR)/string.c.o $(USER_OBJ_DIR)/font_terminus16.c.o
USER_APPS := $(sort $(basename $(notdir $(wildcard userspace/apps/*.c))))
USER_ELFS := $(USER_APPS:%=$(BUILD_DIR)/apps/%.elf)
USER_LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 \
                --build-id=none -T userspace/user.ld

$(USER_OBJ_DIR)/%.c.o: userspace/lib/%.c
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_OBJ_DIR)/%.c.o: kernel/lib/%.c
	@mkdir -p $(dir $@)
	@echo "  CC      $< (user)"
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_OBJ_DIR)/%.c.o: kernel/graphics/%.c
	@mkdir -p $(dir $@)
	@echo "  CC      $< (user)"
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(USER_OBJ_DIR)/%.asm.o: userspace/lib/%.asm
	@mkdir -p $(dir $@)
	@echo "  NASM    $<"
	$(Q)$(NASM) $(NASMFLAGS) $< -o $@

$(USER_OBJ_DIR)/apps/%.c.o: userspace/apps/%.c
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(BUILD_DIR)/apps/%.elf: $(USER_OBJ_DIR)/apps/%.c.o $(USER_LIB_OBJS) userspace/user.ld
	@mkdir -p $(dir $@)
	$(Q)$(LD) $(USER_LDFLAGS) $(USER_LIB_OBJS) $< -o $@
	@echo "  APP     $@"

# Windows test programs (PE32+): built with clang for the MSVC target and
# lld-link against import libraries generated from userspace/win32/*.def.
LLD_LINK ?= $(shell command -v lld-link 2>/dev/null)
DLLTOOL  ?= $(shell command -v llvm-dlltool 2>/dev/null || command -v llvm-dlltool-18 2>/dev/null)
WIN_DIR  := $(BUILD_DIR)/win32
WIN_SRCS := $(wildcard userspace/win32/*.c)
WIN_EXES := $(if $(and $(LLD_LINK),$(DLLTOOL)),$(WIN_SRCS:userspace/win32/%.c=$(BUILD_DIR)/apps/%.exe))
WIN_CFLAGS := --target=x86_64-pc-windows-msvc -O2 -Wall -Wextra -Werror \
    -Wno-unused-function -ffreestanding -fno-builtin -nostdlib \
    -fno-stack-protector -mno-stack-arg-probe -fasynchronous-unwind-tables

$(WIN_DIR)/%.lib: userspace/win32/%.def
	@mkdir -p $(dir $@)
	$(Q)$(DLLTOOL) -m i386:x86-64 -d $< -l $@

$(WIN_DIR)/%.obj: userspace/win32/%.c userspace/win32/win32.h
	@mkdir -p $(dir $@)
	@echo "  CC      $< (win64)"
	$(Q)clang $(WIN_CFLAGS) -c $< -o $@

# Every program links against all import libraries; lld-link only records
# the DLLs it really uses. winbad.exe also gets a library for an API that
# kernel32.dll does not export (the test expects the loader to refuse it).
WIN_IMPLIBS := $(WIN_DIR)/kernel32.lib $(WIN_DIR)/user32.lib $(WIN_DIR)/gdi32.lib \
    $(WIN_DIR)/wintest.lib $(WIN_DIR)/ntdll.lib
$(BUILD_DIR)/apps/winbad.exe: $(WIN_DIR)/winbad-imports.lib
$(BUILD_DIR)/apps/wincrt.exe: $(WIN_DIR)/msvcrt.lib
$(BUILD_DIR)/apps/wincrt.exe: WIN_ENTRY := mainCRTStartup
$(BUILD_DIR)/apps/wincrtio.exe: $(WIN_DIR)/msvcrt.lib
APISET_LIBS := $(patsubst userspace/win32/apiset/%.def,$(WIN_DIR)/%.lib,$(wildcard userspace/win32/apiset/*.def))
$(WIN_DIR)/%.lib: userspace/win32/apiset/%.def
	@mkdir -p $(dir $@)
	$(Q)$(DLLTOOL) -m i386:x86-64 -d $< -l $@
$(BUILD_DIR)/apps/winucrt.exe: $(APISET_LIBS)
$(BUILD_DIR)/apps/winucrt.exe: WIN_ENTRY := mainCRTStartup
# Programs with resources: userspace/win32/<name>.rc -> .res, linked in.
LLVM_RC ?= $(shell command -v llvm-rc 2>/dev/null || command -v llvm-rc-18 2>/dev/null)
$(WIN_DIR)/%.res: userspace/win32/%.rc $(wildcard userspace/win32/*.h)
	@mkdir -p $(dir $@)
	$(Q)$(LLVM_RC) /nologo /I userspace/win32 /FO $@ $<
$(BUILD_DIR)/apps/windlg.exe: $(WIN_DIR)/windlg.res
$(BUILD_DIR)/apps/winaccel.exe: $(WIN_DIR)/winaccel.res
$(BUILD_DIR)/apps/winlist.exe: $(WIN_DIR)/winlist.res
$(BUILD_DIR)/apps/wincrtio.exe: WIN_ENTRY := mainCRTStartup

$(BUILD_DIR)/apps/%.exe: $(WIN_DIR)/%.obj $(WIN_IMPLIBS)
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /nodefaultlib /entry:$(or $(WIN_ENTRY),main) /subsystem:console \
	    /dynamicbase /out:$@ $< $(filter %.lib %.res,$^)
	@echo "  EXE     $@"

# Programs built with the mingw-w64 GCC toolchain (Phase 9.5), unchanged:
# mingw's own CRT start-up code, msvcrt.dll, libgcc/libstdc++ (static).
# Nothing NovaOS-specific is used; they are optional (no mingw, no tests).
MINGW_CC  ?= $(shell command -v x86_64-w64-mingw32-gcc 2>/dev/null)
MINGW_CXX ?= $(shell command -v x86_64-w64-mingw32-g++ 2>/dev/null)
MINGW_C_EXES   := $(if $(MINGW_CC),$(patsubst userspace/mingw/%.c,$(BUILD_DIR)/apps/%.exe,$(wildcard userspace/mingw/*.c)))
MINGW_CXX_EXES := $(if $(MINGW_CXX),$(patsubst userspace/mingw/%.cpp,$(BUILD_DIR)/apps/%.exe,$(wildcard userspace/mingw/*.cpp)))
MINGW_CFLAGS := -O2 -Wall -Wextra -Werror -s
$(BUILD_DIR)/apps/mggui.exe: MINGW_LDFLAGS := -mwindows
# mgexplore (Phase 9.11): comctl32 and bitmap resources drawn at build time.
MINGW_WINDRES ?= $(shell command -v x86_64-w64-mingw32-windres 2>/dev/null)
$(WIN_DIR)/mgexplore/res.o: userspace/mingw/mgexplore.rc userspace/mingw/mgexplore.h tools/mk-explore-bmp.py
	@mkdir -p $(dir $@)
	$(Q)python3 tools/mk-explore-bmp.py $(dir $@)
	$(Q)$(MINGW_WINDRES) -I userspace/mingw -I $(dir $@) $< -o $@
$(BUILD_DIR)/apps/mgexplore.exe: $(WIN_DIR)/mgexplore/res.o
$(BUILD_DIR)/apps/mgexplore.exe: MINGW_LDFLAGS := -mwindows $(WIN_DIR)/mgexplore/res.o -lcomctl32

$(MINGW_C_EXES): $(BUILD_DIR)/apps/%.exe: userspace/mingw/%.c
	@mkdir -p $(dir $@)
	$(Q)$(MINGW_CC) $(MINGW_CFLAGS) $< -o $@ $(MINGW_LDFLAGS)
	@echo "  EXE     $@ (mingw)"

$(MINGW_CXX_EXES): $(BUILD_DIR)/apps/%.exe: userspace/mingw/%.cpp
	@mkdir -p $(dir $@)
	$(Q)$(MINGW_CXX) $(MINGW_CFLAGS) -static $< -o $@ $(MINGW_LDFLAGS)
	@echo "  EXE     $@ (mingw, C++)"

WIN_EXES += $(if $(WIN_EXES),$(MINGW_C_EXES) $(MINGW_CXX_EXES))

# Real open-source programs, unmodified, built for Windows with mingw-w64
# (Phase 9.8): Lua 5.4 and the SQLite shell. tools/fetch-win-ports.sh
# downloads the pinned sources into third_party/ (not in the repository).
LUA_DIR    := third_party/lua-5.4.7/src
SQLITE_DIR := third_party/sqlite-3470200
PORT_DIR   := $(BUILD_DIR)/ports
LUA_SRCS   := lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser \
    lstate lstring ltable ltm lundump lvm lzio lauxlib lbaselib lcorolib ldblib liolib lmathlib \
    loadlib loslib lstrlib ltablib lutf8lib linit lua
LUA_OBJS   := $(LUA_SRCS:%=$(PORT_DIR)/lua/%.o)
PORT_SCRIPTS := lua-test.lua sqltest.sql sqltest2.sql sqlconc-a.sql sqlconc-b.sql sqlconc-check.sql
PORT_EXES  := $(if $(and $(MINGW_CC),$(WIN_EXES)),$(BUILD_DIR)/apps/lua.exe $(BUILD_DIR)/apps/sqlite3.exe \
    $(PORT_SCRIPTS:%=$(BUILD_DIR)/apps/%))

$(LUA_DIR)/lua.c $(SQLITE_DIR)/sqlite3.c $(SQLITE_DIR)/shell.c: tools/fetch-win-ports.sh
	tools/fetch-win-ports.sh
	@touch $(LUA_DIR)/lua.c $(SQLITE_DIR)/sqlite3.c $(SQLITE_DIR)/shell.c

$(PORT_DIR)/lua/%.o: $(LUA_DIR)/lua.c
	@mkdir -p $(dir $@)
	@echo "  CC      $(LUA_DIR)/$*.c (mingw)"
	$(Q)$(MINGW_CC) -O2 -std=gnu99 -c $(LUA_DIR)/$*.c -o $@

$(BUILD_DIR)/apps/lua.exe: $(LUA_OBJS)
	@mkdir -p $(dir $@)
	$(Q)$(MINGW_CC) -s $(LUA_OBJS) -o $@
	@echo "  EXE     $@ (Lua 5.4.7, mingw)"

$(PORT_DIR)/sqlite/%.o: $(SQLITE_DIR)/sqlite3.c
	@mkdir -p $(dir $@)
	@echo "  CC      $(SQLITE_DIR)/$*.c (mingw, slow)"
	$(Q)$(MINGW_CC) -O2 -c $(SQLITE_DIR)/$*.c -o $@

# Wine's msvcrt cannot read the console in _O_WTEXT mode: see wtext-shim.c.
$(PORT_DIR)/sqlite/shell.o: $(SQLITE_DIR)/sqlite3.c
	@mkdir -p $(dir $@)
	@echo "  CC      $(SQLITE_DIR)/shell.c (mingw, _setmode shim)"
	$(Q)$(MINGW_CC) -O2 -D_setmode=nova_setmode -c $(SQLITE_DIR)/shell.c -o $@

$(PORT_DIR)/sqlite/wtext-shim.o: userspace/ports/wtext-shim.c
	@mkdir -p $(dir $@)
	$(Q)$(MINGW_CC) -O2 -Wall -Wextra -Werror -c $< -o $@

$(BUILD_DIR)/apps/sqlite3.exe: $(PORT_DIR)/sqlite/sqlite3.o $(PORT_DIR)/sqlite/shell.o \
    $(PORT_DIR)/sqlite/wtext-shim.o
	@mkdir -p $(dir $@)
	$(Q)$(MINGW_CC) -s $^ -o $@
	@echo "  EXE     $@ (SQLite 3.47.2, mingw)"

$(BUILD_DIR)/apps/lua-test.lua: userspace/ports/lua-test.lua
	@mkdir -p $(dir $@)
	cp $< $@

$(BUILD_DIR)/apps/%.sql: userspace/ports/%.sql
	@mkdir -p $(dir $@)
	cp $< $@

WIN_EXES += $(PORT_EXES)

# The NovaOS Windows DLLs (Phase 8.5): real PE32+ DLLs, no C runtime.
# lld-link writes each DLL's import library next to its objects.
WIN_DLL_NAMES := ntdll kernel32 gdi32 user32 comctl32 wintest
WIN_DLLS := $(if $(and $(LLD_LINK),$(DLLTOOL)),$(WIN_DLL_NAMES:%=$(BUILD_DIR)/apps/%.dll))

$(WIN_DIR)/dll/%.obj: userspace/windll/%.c userspace/windll/nt.h kernel/include/nova/syscall.h
	@mkdir -p $(dir $@)
	@echo "  CC      $< (win64 dll)"
	$(Q)clang $(WIN_CFLAGS) -Ikernel/include -c $< -o $@

$(WIN_DIR)/dll/%.obj: userspace/windll/%.S
	@mkdir -p $(dir $@)
	@echo "  AS      $< (win64 dll)"
	$(Q)clang --target=x86_64-pc-windows-msvc -c $< -o $@

NTDLL_OBJS := $(WIN_DIR)/dll/ntdll.obj $(WIN_DIR)/dll/ntdll_except.obj $(WIN_DIR)/dll/ntdll_asm.obj
$(BUILD_DIR)/apps/ntdll.dll: $(NTDLL_OBJS)
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /noentry /dynamicbase \
	    /export:RtlCaptureContext /implib:$(WIN_DIR)/ntdll.lib /out:$@ $(NTDLL_OBJS)
	@echo "  DLL     $@"

KERNEL32_OBJS := $(WIN_DIR)/dll/kernel32.obj $(WIN_DIR)/dll/kernel32_env.obj \
    $(WIN_DIR)/dll/kernel32_file.obj $(WIN_DIR)/dll/kernel32_res.obj \
    $(WIN_DIR)/dll/kernel32_misc.obj
$(BUILD_DIR)/apps/kernel32.dll: $(KERNEL32_OBJS) userspace/windll/kernel32.def $(WIN_DIR)/ntdll.lib
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /entry:DllMain /dynamicbase \
	    /def:userspace/windll/kernel32.def /implib:$(WIN_DIR)/kernel32.lib /out:$@ \
	    $(KERNEL32_OBJS) $(WIN_DIR)/ntdll.lib
	@echo "  DLL     $@"

$(BUILD_DIR)/apps/wintest.dll: $(WIN_DIR)/dll/wintest.obj userspace/windll/wintest.def
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /entry:DllMain /dynamicbase \
	    /def:userspace/windll/wintest.def /implib:$(WIN_DIR)/wintest.lib /out:$@ $<
	@echo "  DLL     $@"

# Wine's C runtime (a PE DLL) from the host's Wine installation, if there
# is one; it is copied into the image, not stored in the repository.
WINE_DLL_DIR ?= /usr/lib/x86_64-linux-gnu/wine/x86_64-windows
WINE_DLL_NAMES := msvcrt ucrtbase
WINE_DLLS := $(if $(WIN_DLLS),$(foreach d,$(WINE_DLL_NAMES),$(if $(wildcard $(WINE_DLL_DIR)/$(d).dll),$(BUILD_DIR)/apps/$(d).dll)))
$(BUILD_DIR)/apps/%.dll: $(WINE_DLL_DIR)/%.dll
	@mkdir -p $(dir $@)
	cp $< $@
WIN_DLLS += $(WINE_DLLS)

# gdi32 draws text with the kernel's Terminus font (the same C file).
$(WIN_DIR)/dll/font_terminus16.obj: kernel/graphics/font_terminus16.c
	@mkdir -p $(dir $@)
	$(Q)clang $(WIN_CFLAGS) -Ikernel/include -c $< -o $@

GDI32_OBJS := $(WIN_DIR)/dll/gdi32.obj $(WIN_DIR)/dll/font_terminus16.obj
$(BUILD_DIR)/apps/gdi32.dll: $(GDI32_OBJS) $(WIN_DIR)/ntdll.lib
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /noentry /dynamicbase \
	    /implib:$(WIN_DIR)/gdi32.lib /out:$@ $(GDI32_OBJS) $(WIN_DIR)/ntdll.lib
	@echo "  DLL     $@"

$(BUILD_DIR)/apps/user32.dll: $(WIN_DIR)/dll/user32.obj $(WIN_DIR)/gdi32.lib $(WIN_DIR)/ntdll.lib \
                              $(WIN_DIR)/kernel32.lib
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /entry:DllMain /dynamicbase \
	    /implib:$(WIN_DIR)/user32.lib /out:$@ $< $(WIN_DIR)/gdi32.lib $(WIN_DIR)/ntdll.lib \
	    $(WIN_DIR)/kernel32.lib
	@echo "  DLL     $@"

# The common controls (Phase 9.11), written against user32/gdi32 only.
$(BUILD_DIR)/apps/comctl32.dll: $(WIN_DIR)/dll/comctl32.obj $(WIN_DIR)/user32.lib $(WIN_DIR)/gdi32.lib \
                                $(WIN_DIR)/ntdll.lib
	@mkdir -p $(dir $@)
	$(Q)$(LLD_LINK) /nologo /dll /nodefaultlib /entry:DllMain /dynamicbase \
	    /implib:$(WIN_DIR)/comctl32.lib /out:$@ $< $(WIN_DIR)/user32.lib $(WIN_DIR)/gdi32.lib \
	    $(WIN_DIR)/ntdll.lib
	@echo "  DLL     $@"

$(WIN_DIR)/comctl32.lib: $(BUILD_DIR)/apps/comctl32.dll ;
$(WIN_DIR)/gdi32.lib: $(BUILD_DIR)/apps/gdi32.dll ;
$(WIN_DIR)/user32.lib: $(BUILD_DIR)/apps/user32.dll ;
$(WIN_DIR)/ntdll.lib: $(BUILD_DIR)/apps/ntdll.dll ;
$(WIN_DIR)/kernel32.lib: $(BUILD_DIR)/apps/kernel32.dll ;
$(WIN_DIR)/wintest.lib: $(BUILD_DIR)/apps/wintest.dll ;

# Programs written against the standard C library (mlibc, ported in
# ports/mlibc): userspace/libc-apps/<name>.c -> build/apps/<name>.elf
SYSROOT     := $(BUILD_DIR)/sysroot
MLIBC_STAMP := $(SYSROOT)/lib/libc.a
LIBC_APPS   := $(sort $(basename $(notdir $(wildcard userspace/libc-apps/*.c))))
LIBC_ELFS   := $(LIBC_APPS:%=$(BUILD_DIR)/apps/%.elf)
LIBC_CFLAGS := --target=x86_64-unknown-elf -O2 -g -Wall -Wextra -Werror \
    -ffreestanding -fno-stack-protector -nostdinc \
    -isystem $(SYSROOT)/include -isystem $(shell clang -print-resource-dir)/include
LIBC_LIBS   := $(SYSROOT)/lib/libc.a $(SYSROOT)/lib/libm.a $(SYSROOT)/lib/libpthread.a \
    $(shell clang -print-libgcc-file-name --rtlib=compiler-rt)

$(MLIBC_STAMP): tools/build-mlibc.sh ports/mlibc/cross-nova.ini $(shell find ports/mlibc -type f)
	tools/build-mlibc.sh

$(OBJ_DIR)/libc-apps/%.o: userspace/libc-apps/%.c $(MLIBC_STAMP)
	@mkdir -p $(dir $@)
	@echo "  CC      $< (mlibc)"
	$(Q)clang $(LIBC_CFLAGS) -c $< -o $@

$(BUILD_DIR)/apps/%.elf: $(OBJ_DIR)/libc-apps/%.o $(MLIBC_STAMP)
	@mkdir -p $(dir $@)
	$(Q)ld.lld -static -nostdlib -z max-page-size=4096 $(SYSROOT)/lib/crt1.o \
	    $< $(LIBC_LIBS) -o $@
	@echo "  APP     $@ (mlibc)"

.PHONY: mlibc
mlibc: $(MLIBC_STAMP)

MODULE_FILES := $(notdir $(USER_ELFS) $(LIBC_ELFS) $(WIN_EXES) $(WIN_DLLS))

.PHONY: apps
apps: $(USER_ELFS) $(LIBC_ELFS) $(WIN_EXES) $(WIN_DLLS)

-include $(USER_LIB_OBJS:.o=.d) $(USER_APPS:%=$(USER_OBJ_DIR)/apps/%.c.d)

# ----------------------------------------------------------------- qemu
QEMU_ACCEL := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo "-accel kvm -cpu host" || echo "-accel tcg -cpu max")
# No -no-shutdown here: QEMU must exit when NovaOS powers off ("exit" in the
# shell). Reboots really reboot. (The headless tests use their own flags.)
QEMU_SMP   ?= 4
# USB keyboard + mouse on an xHCI controller (QEMU then routes the keyboard
# to USB). Use QEMU_DEVICES= to fall back to the PS/2 keyboard only.
QEMU_DEVICES ?= -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0 \
                $(QEMU_AUDIO)
# Sound through the host's PipeWire/PulseAudio (QEMU_AUDIO= to disable).
QEMU_AUDIO ?= -audiodev pa,id=snd0 -device AC97,audiodev=snd0
QEMU_FLAGS := -M q35 -m 512M -smp $(QEMU_SMP) $(QEMU_ACCEL) -boot d $(QEMU_DEVICES)
OVMF_CODE  ?= /usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS  ?= /usr/share/OVMF/OVMF_VARS_4M.fd

# ----------------------------------------------------------------- targets
.PHONY: all kernel iso run run-uefi test test-faults deps check-tools clean distclean

all: kernel

kernel: $(KERNEL)

$(KERNEL): $(OBJS) $(LINKER_SCRIPT)
	@mkdir -p $(dir $@)
	$(Q)$(LD) $(LDFLAGS) $(OBJS) -o $@
	@echo "  KERNEL  $@"

$(OBJ_DIR)/%.c.o: %.c $(LIMINE_H)
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(OBJ_DIR)/%.asm.o: %.asm
	@mkdir -p $(dir $@)
	@echo "  NASM    $<"
	$(Q)$(NASM) $(NASMFLAGS) $< -o $@

-include $(DEPS)

# --- third-party bootloader ---------------------------------------------
deps: $(LIMINE_TOOL) $(LIMINE_H)

$(LIMINE_DIR)/.fetched:
	@mkdir -p $(THIRD_PARTY)
	rm -rf $(LIMINE_DIR)
	git clone --depth=1 --branch=$(LIMINE_BRANCH) $(LIMINE_URL) $(LIMINE_DIR)
	@touch $@

$(LIMINE_TOOL): $(LIMINE_DIR)/.fetched
	$(MAKE) -C $(LIMINE_DIR) CC=cc

$(LIMINE_H):
	@mkdir -p $(THIRD_PARTY)
	rm -rf $(LIMINE_PROTO_DIR)
	git clone --depth=1 $(LIMINE_PROTO_URL) $(LIMINE_PROTO_DIR)

# --- bootable image -------------------------------------------------------
iso: $(ISO)

$(ISO): $(KERNEL) $(USER_ELFS) $(LIBC_ELFS) $(WIN_EXES) $(WIN_DLLS) boot/limine.conf $(LIMINE_TOOL)
	@command -v $(XORRISO) >/dev/null || { echo "error: xorriso not found (sudo apt install xorriso)"; exit 1; }
	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	cp $(KERNEL) $(ISO_ROOT)/boot/novaos.elf
	mkdir -p $(ISO_ROOT)/boot/apps
	cp $(USER_ELFS) $(LIBC_ELFS) $(WIN_EXES) $(WIN_DLLS) $(ISO_ROOT)/boot/apps/
	awk -v mods="$(MODULE_FILES)" '/@MODULES@/ { n = split(mods, a, " "); \
	    for (i = 1; i <= n; i++) printf "    module_path: boot():/boot/apps/%s\n", a[i]; \
	    next } { print }' boot/limine.conf > $(ISO_ROOT)/boot/limine/limine.conf
	cp $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin \
	   $(LIMINE_DIR)/limine-uefi-cd.bin $(ISO_ROOT)/boot/limine/
	cp $(LIMINE_DIR)/BOOTX64.EFI $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT)/EFI/BOOT/
	$(XORRISO) -as mkisofs -R -r -J \
	    -b boot/limine/limine-bios-cd.bin \
	    -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
	    -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
	    -efi-boot-part --efi-boot-image --protective-msdos-label \
	    $(ISO_ROOT) -o $@ 2>&1 | grep -v '^xorriso : UPDATE' || true
	@test -s $@ || { echo "error: ISO was not created"; exit 1; }
	./$(LIMINE_TOOL) bios-install $@ >/dev/null
	@echo "  ISO     $@"

# --- QEMU -----------------------------------------------------------------
run: $(ISO)
	$(QEMU) $(QEMU_FLAGS) -cdrom $(ISO) -serial stdio

$(BUILD_DIR)/ovmf_vars.fd:
	@mkdir -p $(dir $@)
	cp $(OVMF_VARS) $@

run-uefi: $(ISO) $(BUILD_DIR)/ovmf_vars.fd
	$(QEMU) $(QEMU_FLAGS) \
	    -drive if=pflash,format=raw,unit=0,file=$(OVMF_CODE),readonly=on \
	    -drive if=pflash,format=raw,unit=1,file=$(BUILD_DIR)/ovmf_vars.fd \
	    -cdrom $(ISO) -serial stdio

# Boot on BIOS and UEFI, type shell commands through the emulated PS/2
# keyboard, and check that "exit" powers QEMU off and "reboot" resets it.
TEST_KEYS := shift-h i ret u p t i m e ret m e m ret x y z backspace backspace ret
test: $(ISO)
	tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test
	KEYS="$(TEST_KEYS)" KEYS_EXPECT="command: 'x'" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test
	EXPECT_EXIT=1 KEYS="e x i t ret" KEYS_EXPECT="shutdown requested" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-exit
	EXPECT_EXIT=1 KEYS="r e b o o t ret" KEYS_EXPECT="reboot requested" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test-reboot
	@# PCI: device behind a PCIe root port (bridge recursion, ECAM) and an
	@# i440fx machine without MCFG (legacy 0xCF8/0xCFC access).
	QEMU_EXTRA="-device pcie-root-port,id=rp1,chassis=1 -device qemu-xhci,bus=rp1" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test-pci "01:00.0 1b36:000d"
	QEMU_EXTRA="-M pc" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-pci-legacy "using legacy 0xCF8/0xCFC"
	@# AHCI: read/write test on a generated image, verified on the host; a disk
	@# with a non-QEMU model must stay read-only and untouched.
	python3 tools/test-disk.py create $(BUILD_DIR)/test-disk.img
	QEMU_EXTRA="-drive id=td,file=$(BUILD_DIR)/test-disk.img,format=raw,if=none -device ide-hd,drive=td,bus=ide.4" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test-disk "disk self-test: PASS (sata0)"
	python3 tools/test-disk.py verify $(BUILD_DIR)/test-disk.img
	python3 tools/test-disk.py create $(BUILD_DIR)/test-disk-ro.img
	QEMU_EXTRA="-drive id=td,file=$(BUILD_DIR)/test-disk-ro.img,format=raw,if=none -device ide-hd,drive=td,bus=ide.4,model=ACME-REAL-DISK" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-disk-ro "read-only: write refused"
	python3 tools/test-disk.py untouched $(BUILD_DIR)/test-disk-ro.img
	@# SMP: 4 CPUs online with their own timers; a panic stops all others.
	QEMU_EXTRA="-smp 4" KEYS="c p u s ret" KEYS_EXPECT="command: 'cpus'" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test-smp "4 of 4 CPUs online"
	@$(MAKE) -s KTEST=panic iso >/dev/null
	QEMU_EXTRA="-smp 4" tools/qemu-test.sh bios $(BUILD_DIR)/novaos-ktest-panic.iso \
	    $(BUILD_DIR)/test-smp-panic "3 of 3 other CPU(s) stopped"
	@# USB: xHCI + HID keyboard (typing reaches the shell) and mouse; then a
	@# keyboard hot-plugged at run time, and full-speed (USB 1.1) devices.
	QEMU_EXTRA="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0" \
	    KEYS="l s u s b ret" KEYS_EXPECT="command: 'lsusb'" \
	    tools/qemu-test.sh uefi $(ISO) $(BUILD_DIR)/test-usb "1 keyboard(s), 1 mouse/mice"
	QEMU_EXTRA="-device qemu-xhci,id=xhci -device usb-mouse,bus=xhci.0" \
	    MON_CMDS="mouse_move 40 30;mouse_button 1;mouse_button 0;device_add usb-kbd,id=k2,bus=xhci.0" \
	    KEYS="m o u s e ret" KEYS_EXPECT="mouse: x=680 y=430" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-usb-hotplug "Welcome to NovaOS!"
	QEMU_EXTRA="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0,usb_version=1" \
	    KEYS="u p t i m e ret" KEYS_EXPECT="command: 'uptime'" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-usb-fs "full-speed device"
	@# Userspace: programs from the shell; syscalls, isolation, preemption.
	tools/test-user.sh $(ISO) $(BUILD_DIR)/test-user
	tools/test-games.sh $(ISO) $(BUILD_DIR)/test-games
	tools/test-audio.sh $(ISO) $(BUILD_DIR)/test-audio
	tools/test-win32.sh $(ISO) $(BUILD_DIR)/test-win32
	tools/test-fs.sh $(ISO) $(BUILD_DIR)/test-fs
	tools/test-console.sh $(ISO) $(BUILD_DIR)/test-console
	tools/test-comctl.sh $(ISO) $(BUILD_DIR)/test-comctl
	tools/test-threads.sh $(ISO) $(BUILD_DIR)/test-threads
	tools/test-libc.sh $(ISO) $(BUILD_DIR)/test-libc
	@# Desktop: drag, close, start menu, taskbar focus/minimise, typing; a
	@# panic on top of the desktop; and text mode (gui=off).
	tools/test-desktop.sh $(ISO) $(BUILD_DIR)/test-gui
	KEYS="c r a s h ret" KEYS_EXPECT="crash requested from the shell" \
	    tools/qemu-test.sh bios $(ISO) $(BUILD_DIR)/test-gui-panic "desktop started"
	@$(MAKE) -s KTEST=textmode iso >/dev/null
	KEYS="h e l p ret" KEYS_EXPECT="command: 'help'" \
	    tools/qemu-test.sh bios $(BUILD_DIR)/novaos-ktest-textmode.iso $(BUILD_DIR)/test-textmode "Welcome to NovaOS!"
	@! grep -q "desktop started" $(BUILD_DIR)/test-textmode/serial-bios.log
	@# Fallback interrupt hardware (8259 PIC + PIT), forced by a test build.
	@$(MAKE) -s KTEST=legacy iso >/dev/null
	KEYS="$(TEST_KEYS)" KEYS_EXPECT="command: 'x'" \
	    tools/qemu-test.sh bios $(BUILD_DIR)/novaos-ktest-legacy.iso $(BUILD_DIR)/test-legacy

# Each fault test is built as its own ISO and must produce the expected
# serial output (an exception report, or continued execution for int3).
test-faults:
	@tools/test-faults.sh

# --- housekeeping ---------------------------------------------------------
check-tools:
	@tools/check-tools.sh

clean:
	rm -rf $(BUILD_DIR)

distclean: clean
	rm -rf $(THIRD_PARTY)
