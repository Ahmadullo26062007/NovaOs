#!/usr/bin/env bash
# NovaOS — check that the host has every tool needed to build and run.
# Read-only: it never installs anything.
set -u

missing_pkgs=()
check() {   # check <command> <apt-package> <purpose>
    if command -v "$1" >/dev/null 2>&1; then
        printf '  [ok]      %-20s %s\n' "$1" "$( ($1 --version 2>/dev/null || $1 -V 2>/dev/null) | grep -m1 -i version)"
    else
        printf '  [MISSING] %-20s (%s) — %s\n' "$1" "$2" "$3"
        missing_pkgs+=("$2")
    fi
}

echo "NovaOS build environment:"
check clang              clang        "C compiler (default toolchain)"
check ld.lld             lld          "linker (default toolchain)"
check nasm               nasm         "assembler (used from Phase 2)"
check xorriso            xorriso      "ISO image creation"
check qemu-system-x86_64 qemu-system-x86 "emulator"
check make               make         "build system"
check git                git          "fetching Limine"
check python3            python3      "font/screenshot tools"
check socat              socat        "QEMU monitor in 'make test'"

if [ -f /usr/share/OVMF/OVMF_CODE_4M.fd ]; then
    echo "  [ok]      OVMF                 /usr/share/OVMF/OVMF_CODE_4M.fd"
else
    echo "  [MISSING] OVMF                 (ovmf) — UEFI firmware for QEMU"
    missing_pkgs+=(ovmf)
fi

if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then
    echo "  [ok]      KVM acceleration"
else
    echo "  [info]    /dev/kvm not accessible — QEMU will use slower TCG"
fi

if [ ${#missing_pkgs[@]} -gt 0 ]; then
    echo
    echo "Install the missing packages with:"
    echo "  sudo apt install ${missing_pkgs[*]}"
    exit 1
fi
echo
echo "All tools present."
