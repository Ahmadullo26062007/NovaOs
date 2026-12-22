#!/usr/bin/env bash
# Lists the imports of a PE file as "dll!function" (needs x86_64-w64-mingw32-objdump).
x86_64-w64-mingw32-objdump -p "$1" | awk '
    /DLL Name:/ { dll = tolower($3); next }
    /^$/ { dll = ""; next }
    dll && $1 ~ /^[0-9a-f]+$/ && $2 ~ /^[0-9]+$/ && NF >= 3 { print dll "!" $3 }'
