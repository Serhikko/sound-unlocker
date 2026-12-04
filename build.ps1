param(
    [switch]$Test,
    [switch]$Clean,
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$BuildDir = if ($OutDir) { $OutDir } else { Join-Path $Root "build" }

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}
if (-not (Test-Path $BuildDir)) {
    New-Item -ItemType Directory -Path $BuildDir | Out-Null
}

$Gxx = "C:\msys64\ucrt64\bin\g++.exe"
$Windres = "C:\msys64\ucrt64\bin\windres.exe"
if (-not (Test-Path $Gxx)) { $Gxx = "g++" }
if (-not (Test-Path $Windres)) { $Windres = "windres" }

# 1. Generate multi-res icon if missing
$IconPath = Join-Path $Root "assets\soundunlocker.ico"
if (-not (Test-Path $IconPath)) {
    Write-Host "[1/4] Generating application icon..." -ForegroundColor Cyan
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Root "scripts\generate-icon.ps1") -OutPath $IconPath
}

# 2. Compile Windows resource (.ico + DPI manifest)
Write-Host "[2/4] Compiling Windows resources..." -ForegroundColor Cyan
$ResObj = Join-Path $BuildDir "app_res.o"
& $Windres (Join-Path $Root "src\app.rc") -O coff -o $ResObj
if ($LASTEXITCODE -ne 0) { throw "windres failed" }

$PrefixFlag = "-ffile-prefix-map=$Root=."

# 3. Compile 64-bit VST2 Limiter & Boost Plugin (SoundUnlockerDSP.dll)
Write-Host "[3/4] Building SoundUnlockerDSP.dll (64-bit VST2 Limiter)..." -ForegroundColor Cyan
$VstDll = Join-Path $BuildDir "SoundUnlockerDSP.dll"
& $Gxx -std=c++20 -O2 -s -Wall -Wextra -shared `
    $PrefixFlag `
    -static `
    (Join-Path $Root "src\vst\vst2_plugin.cpp") `
    (Join-Path $Root "src\vst\vst2_plugin.def") `
    -o $VstDll
if ($LASTEXITCODE -ne 0) { throw "SoundUnlockerDSP.dll build failed" }

# 4. Compile SoundUnlocker.exe (Native Direct2D + WASAPI + Tray GUI)
Write-Host "[4/4] Building SoundUnlocker.exe (Native Windows GUI)..." -ForegroundColor Cyan
$AppExe = Join-Path $BuildDir "SoundUnlocker.exe"
& $Gxx -std=c++20 -O2 -s -Wall -Wextra -mwindows -municode `
    $PrefixFlag `
    -DUNICODE -D_UNICODE `
    -static `
    (Join-Path $Root "src\main.cpp") `
    (Join-Path $Root "src\core\settings.cpp") `
    (Join-Path $Root "src\audio\eqapo_backend.cpp") `
    (Join-Path $Root "src\audio\wasapi_engine.cpp") `
    (Join-Path $Root "src\ui\main_window.cpp") `
    $ResObj `
    -ld2d1 -ldwrite -ldwmapi -lole32 -luuid -lshell32 -luser32 -lgdi32 -ladvapi32 -lavrt -lpsapi `
    -o $AppExe
if ($LASTEXITCODE -ne 0) { throw "SoundUnlocker.exe build failed" }

# Copy setup helper next to exe for standalone distribution
Copy-Item (Join-Path $Root "scripts\setup-engine.ps1") (Join-Path $BuildDir "setup-engine.ps1") -Force

Write-Host ""
Write-Host "Build succeeded!" -ForegroundColor Green
Write-Host "  App: $AppExe"
Write-Host "  VST: $VstDll"

if ($Test) {
    Write-Host ""
    Write-Host "[TEST] Building & running automated test suite..." -ForegroundColor Cyan
    $TestExe = Join-Path $BuildDir "test_soundunlocker.exe"
    & $Gxx -std=c++20 -O2 -Wall -Wextra `
        -DUNICODE -D_UNICODE `
        -static-libgcc -static-libstdc++ `
        (Join-Path $Root "tests\test_soundunlocker.cpp") `
        (Join-Path $Root "src\core\settings.cpp") `
        (Join-Path $Root "src\audio\eqapo_backend.cpp") `
        "-Wl,-Bstatic" -lwinpthread "-Wl,-Bdynamic" `
        -lole32 -lshell32 -ladvapi32 `
        -o $TestExe
    if ($LASTEXITCODE -ne 0) { throw "Test build failed" }

    & $TestExe $VstDll
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed" }

    Write-Host "[TEST] Running SoundUnlocker.exe --self-test..." -ForegroundColor Cyan
    & $AppExe --self-test
    if ($LASTEXITCODE -ne 0) { throw "Self-test failed" }
}
