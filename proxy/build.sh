#!/bin/sh
# Builds the 32-bit d3d9.dll with clang + lld-link (no CRT, no Windows SDK) -> build/trace/d3d9.dll
set -e
cd "$(dirname "$0")"; mkdir -p build/trace
llvm-dlltool -m i386 -d kernel32.def -l build/kernel32.lib -k
llvm-dlltool -m i386 -d user32.def -l build/user32.lib
clang --target=i686-pc-windows-msvc -O2 -ffreestanding -fno-stack-protector -fno-builtin -Wno-incompatible-library-redeclaration -c ds3trace.c -o build/trace/ds3trace.obj
lld-link /dll /nodefaultlib /entry:DllMain@12 /safeseh:no /def:exports.def /out:build/trace/d3d9.dll build/trace/ds3trace.obj build/kernel32.lib build/user32.lib
