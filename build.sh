#!/bin/sh
# Builds vgapatch.exe (Windows x64, kernel32 only, no C library) and a native copy
# of the same code for testing. Needs clang, lld and llvm (llvm-dlltool).
set -e
cd "$(dirname "$0")"; mkdir -p out
llvm-dlltool -m i386:x86-64 -d kernel32.def -l out/kernel32.lib
clang --target=x86_64-pc-windows-msvc -c -O2 -ffreestanding -fno-builtin -fno-stack-protector \
      -mno-stack-arg-probe -Wall -Wextra -Werror -o out/vgapatch.obj vgapatch.c
lld-link /nologo /subsystem:console /entry:mainCRTStartup /nodefaultlib /machine:x64 /release \
      /opt:ref /incremental:no /filealign:512 /Brepro /out:out/vgapatch.exe out/vgapatch.obj out/kernel32.lib
cc -DVP_POSIX -O2 -Wall -Wextra -Werror -o out/vgapatch_host vgapatch.c
echo "built out/vgapatch.exe and out/vgapatch_host"
