#!/usr/bin/env bash
# Builds the coverage DLL (tools/cover/cover.c) into build/cover/version.dll with 32-bit MinGW.
#   bash scratch/s77/hostwall.sh bash tools/cover/build.sh
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$root/build/cover"
mkdir -p "$out"
i686-w64-mingw32-gcc -O1 -Wall -Wextra -shared -nostdlib -static-libgcc -Wl,--entry,_DllMain@12 -Wl,--enable-stdcall-fixup \
  -o "$out/version.dll" "$root/tools/cover/cover.c" "$root/hook/version.def" -lkernel32
i686-w64-mingw32-objdump -p "$out/version.dll" | grep -c "Forward_\|GetFileVersionInfo\|Ver[A-Z]" | sed 's/^/export lines: /'
i686-w64-mingw32-gcc -O2 -o "$out/obinput.exe" "$root/tools/obinput.c" -luser32
echo "built $out/version.dll and $out/obinput.exe"
