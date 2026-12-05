#!/bin/sh
# Buduje statyczna Lua (static-PIE) ze zrodel z lua.org do linux-bin/lua.
# Uruchamiane w WSL przez build.ps1; potrzebny tylko gcc.
set -e
cd "$(dirname "$0")/../.."
ver=lua-5.4.9
sum=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6
echo "$sum  build/lua/$ver.tar.gz" | sha256sum -c -
tar -xzf build/lua/$ver.tar.gz -C build/lua
mkdir -p linux-bin
cd build/lua/$ver/src
# Wszystko oprocz luac.c (osobny program). LUA_USE_POSIX: isatty, mkstemp itd.
gcc -std=gnu99 -O2 -static-pie -fPIE -DLUA_USE_POSIX -s -o ../../../../linux-bin/lua \
    $(ls *.c | grep -v '^luac\.c$') -lm
echo "Gotowe: linux-bin/lua"
