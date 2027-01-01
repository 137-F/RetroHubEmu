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

Write-Host "Baixando cores libretro (SNES, GBA, PS2, 3DS) para dist-win\cores\..." -ForegroundColor Yellow
$baseUrl = "https://buildbot.libretro.com/nightly/windows/x86_64/latest"
$cores = @("snes9x_libretro", "mgba_libretro", "pcsx2_libretro", "azahar_libretro")
foreach ($core in $cores) {
    $dllPath = Join-Path "dist-win\cores" "$core.dll"
    if (Test-Path -LiteralPath $dllPath) {
        Write-Host "  [OK] $core.dll ja presente" -ForegroundColor DarkGray
        continue
    }
    $zipPath = Join-Path "dist-win\cores" "$core.dll.zip"
    Write-Host "  Baixando $core.dll.zip..."
    Invoke-WebRequest -Uri "$baseUrl/$core.dll.zip" -OutFile $zipPath -UserAgent "RetroHubEmu/0.1"
    Expand-Archive -LiteralPath $zipPath -DestinationPath "dist-win\cores" -Force
    Remove-Item -LiteralPath $zipPath -Force
    if (-not (Test-Path -LiteralPath $dllPath) -or (Get-Item -LiteralPath $dllPath).Length -le 102400) {
        throw "Falha ao instalar core: $dllPath"
    }
}

Write-Host "`nPronto! Executavel gerado em: dist-win\RetroHubEmu.exe" -ForegroundColor Green
