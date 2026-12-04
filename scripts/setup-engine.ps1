<#
.SYNOPSIS
    SoundUnlocker System-Wide Audio Engine Setup Helper
.DESCRIPTION
    Configures Equalizer APO for zero-latency system-wide 600% Windows audio boosting:
      1. Guides downloading Equalizer APO (if missing) from the official SourceForge release
      2. Grants standard Users modify access to Equalizer APO's config folder (no UAC prompts during daily use)
      3. Installs SoundUnlockerDSP.dll (our custom 64-bit Anti-Clip Lookahead Limiter VST2 plugin)
      4. Opens Equalizer APO Configurator so you can check your Headphones / Speakers
#>
param(
    [ValidateSet("InstallAll", "FixPermissions", "InstallVst", "OpenConfigurator")]
    [string]$Action = "InstallAll"
)

$ErrorActionPreference = "Stop"

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-EqApoPaths {
    $install = $null
    $config = $null
    try {
        $reg = Get-ItemProperty -Path "HKLM:\SOFTWARE\EqualizerAPO" -ErrorAction SilentlyContinue
        if ($reg) {
            $install = $reg.InstallPath
            $config = $reg.ConfigPath
        }
    } catch {}
    if (-not $install -and (Test-Path "C:\Program Files\EqualizerAPO")) {
        $install = "C:\Program Files\EqualizerAPO"
    }
    if (-not $config -and $install -and (Test-Path "$install\config")) {
        $config = "$install\config"
    }
    return @{ InstallPath = $install; ConfigPath = $config }
}

function Grant-ConfigPermissions([string]$configPath) {
    if (-not $configPath -or -not (Test-Path $configPath)) {
        Write-Warning "Equalizer APO config folder not found yet."
        return $false
    }
    Write-Host "Granting Users modify access to: $configPath" -ForegroundColor Cyan
    $acl = Get-Acl $configPath
    $rule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "BUILTIN\Users",
        "Modify",
        "ContainerInherit,ObjectInherit",
        "None",
        "Allow"
    )
    $acl.SetAccessRule($rule)
    Set-Acl -Path $configPath -AclObject $acl
    Write-Host "OK: SoundUnlocker can now update volume boost live without admin prompts." -ForegroundColor Green
    return $true
}

function Install-VstPlugin([string]$installPath) {
    if (-not $installPath -or -not (Test-Path $installPath)) {
        Write-Warning "Equalizer APO is not installed yet. Install Equalizer APO first."
        return $false
    }

    $candidates = @(
        (Join-Path $PSScriptRoot "SoundUnlockerDSP.dll"),
        (Join-Path $PSScriptRoot "..\build\SoundUnlockerDSP.dll")
    )
    $srcDll = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $srcDll) {
        Write-Warning "SoundUnlockerDSP.dll not found next to setup script."
        return $false
    }

    $vstDir = Join-Path $installPath "VSTPlugins"
    if (-not (Test-Path $vstDir)) {
        New-Item -ItemType Directory -Path $vstDir -Force | Out-Null
    }
    $dstDll = Join-Path $vstDir "SoundUnlockerDSP.dll"
    Copy-Item -Path $srcDll -Destination $dstDll -Force

    # Ensure audiodg.exe (LOCAL SERVICE) and Users can read & execute the DLL
    $acl = Get-Acl $dstDll
    $rxRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "BUILTIN\Users", "ReadAndExecute", "Allow"
    )
    $svcRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "NT AUTHORITY\LOCAL SERVICE", "ReadAndExecute", "Allow"
    )
    $acl.SetAccessRule($rxRule)
    $acl.SetAccessRule($svcRule)
    Set-Acl -Path $dstDll -AclObject $acl

    Write-Host "OK: Installed Anti-Clip Limiter VST to: $dstDll" -ForegroundColor Green
    return $true
}

Write-Host "===============================================" -ForegroundColor Cyan
Write-Host "  SoundUnlocker - System Audio Engine Setup" -ForegroundColor Cyan
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host ""

if (-not (Test-IsAdmin)) {
    Write-Host "Requesting Administrator elevation for setup..." -ForegroundColor Yellow
    Start-Process powershell.exe -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Action $Action"
    exit 0
}

$paths = Get-EqApoPaths

if ($Action -eq "InstallAll") {
    if (-not $paths.InstallPath) {
        Write-Host "Equalizer APO is not installed yet." -ForegroundColor Yellow
        Write-Host "Opening the official Equalizer APO download page (SourceForge)..." -ForegroundColor Cyan
        Start-Process "https://sourceforge.net/projects/equalizerapo/files/latest/download"
        Write-Host ""
        Write-Host "Next steps:" -ForegroundColor Green
        Write-Host "  1. Run the downloaded Equalizer APO installer."
        Write-Host "  2. In its Configurator window, check your Headphones / Speakers."
        Write-Host "  3. Return to SoundUnlocker -> Engine & Setup -> click 'Fix Access' and 'Install VST'."
        Write-Host ""
        Read-Host "Press Enter to close"
        exit 0
    }

    Grant-ConfigPermissions $paths.ConfigPath | Out-Null
    Install-VstPlugin $paths.InstallPath | Out-Null

    $cfgExe = Join-Path $paths.InstallPath "Configurator.exe"
    if (Test-Path $cfgExe) {
        Write-Host ""
        Write-Host "Launching Equalizer APO Configurator..." -ForegroundColor Cyan
        Write-Host "-> Check the box next to your Speakers / Headphones, click OK, and reboot if prompted." -ForegroundColor Yellow
        Start-Process $cfgExe
    }
}
elseif ($Action -eq "FixPermissions") {
    Grant-ConfigPermissions $paths.ConfigPath | Out-Null
}
elseif ($Action -eq "InstallVst") {
    Install-VstPlugin $paths.InstallPath | Out-Null
}
elseif ($Action -eq "OpenConfigurator") {
    $cfgExe = if ($paths.InstallPath) { Join-Path $paths.InstallPath "Configurator.exe" } else { $null }
    if ($cfgExe -and (Test-Path $cfgExe)) {
        Start-Process $cfgExe
    } else {
        Write-Warning "Equalizer APO Configurator.exe not found."
    }
}

Write-Host ""
Write-Host "Done! Return to SoundUnlocker and click 'Re-check'." -ForegroundColor Green
Start-Sleep -Seconds 2
