# Buduje testowy program linuksowy (static-PIE bez libc) do linux-bin\ltest
$ErrorActionPreference = 'Stop'
$env:Path = "C:\Program Files\LLVM\bin;" + $env:Path
$root = Join-Path $PSScriptRoot '..\..\..'
New-Item -ItemType Directory -Force "$root\linux-bin", "$root\build" | Out-Null
clang --target=x86_64-unknown-linux-elf -ffreestanding -fno-builtin -fno-stack-protector -fPIE -fvisibility=hidden -O2 -Wall -c "$PSScriptRoot\ltest.c" -o "$root\build\ltest.o"
if ($LASTEXITCODE) { throw 'Blad kompilacji ltest.c' }
ld.lld -pie --no-dynamic-linker -e _start -o "$root\linux-bin\ltest" "$root\build\ltest.o"
if ($LASTEXITCODE) { throw 'Blad linkowania ltest' }
Write-Host 'Gotowe: linux-bin\ltest'
