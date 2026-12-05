# Buduje interpreter Lua dla NaszOS (program linuksowy) -> linux-bin\lua
# Potrzebne: WSL z gcc oraz plik build\lua\lua-5.4.9.tar.gz z https://www.lua.org/ftp/
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
if (-not (Test-Path "$root\build\lua\lua-5.4.9.tar.gz")) {
    throw 'Pobierz https://www.lua.org/ftp/lua-5.4.9.tar.gz do folderu build\lua i uruchom ponownie.'
}
Push-Location $root
try {
    wsl.exe -e sh tools/lua/build.sh
    if ($LASTEXITCODE) { throw 'Blad budowania Lua' }
} finally { Pop-Location }
