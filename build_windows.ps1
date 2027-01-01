# Script para compilar RetroHubEmu.exe no Windows (x64) usando CMake + vcpkg
$ErrorActionPreference = "Stop"

Write-Host "=== RetroHubEmu - Build Windows (.exe) ===" -ForegroundColor Cyan

# Verifica CMake
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-Host "ERRO: CMake nao encontrado. Instale com: winget install Kitware.CMake" -ForegroundColor Red
    exit 1
}

# Verifica/define vcpkg
$VcpkgRoot = $env:VCPKG_ROOT
if (-not $VcpkgRoot -and (Test-Path "C:\vcpkg\vcpkg.exe")) {
    $VcpkgRoot = "C:\vcpkg"
}
if (-not $VcpkgRoot) {
    Write-Host "ERRO: vcpkg nao encontrado. Instale ou defina VCPKG_ROOT:" -ForegroundColor Red
    Write-Host "  git clone https://github.com/microsoft/vcpkg.git C:\vcpkg"
    Write-Host "  C:\vcpkg\bootstrap-vcpkg.bat"
    Write-Host "  setx VCPKG_ROOT C:\vcpkg"
    exit 1
}

Write-Host "Instalando dependencias Windows (sdl2, curl) via vcpkg..." -ForegroundColor Yellow
& "$VcpkgRoot\vcpkg.exe" install sdl2:x64-windows curl:x64-windows

Write-Host "Configurando projeto com CMake..." -ForegroundColor Yellow
cmake -S . -B build-win `
    -DCMAKE_TOOLCHAIN_FILE="$VcpkgRoot\scripts\buildsystems\vcpkg.cmake" `
    -DVCPKG_TARGET_TRIPLET=x64-windows

Write-Host "Compilando RetroHubEmu.exe (Release)..." -ForegroundColor Yellow
cmake --build build-win --config Release

Write-Host "Empacotando saida em dist-win\..." -ForegroundColor Yellow
New-Item -ItemType Directory -Force -Path "dist-win", "dist-win\cores", "dist-win\system", "dist-win\saves", "dist-win\covers", "dist-win\emulators\rpcs3", "dist-win\roms\snes", "dist-win\roms\gba", "dist-win\roms\ps2", "dist-win\roms\3ds", "dist-win\roms\ps3" | Out-Null
Copy-Item "build-win\Release\RetroHubEmu.exe" "dist-win\" -Force
Get-ChildItem "build-win\Release\*.dll" -ErrorAction SilentlyContinue | Copy-Item -Destination "dist-win\" -Force
Copy-Item "assets" "dist-win\assets" -Recurse -Force
Copy-Item "README.md" "dist-win\" -Force

Write-Host "`nPronto! Executavel gerado em: dist-win\RetroHubEmu.exe" -ForegroundColor Green
