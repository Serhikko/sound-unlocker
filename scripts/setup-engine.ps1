<#
.SYNOPSIS
    SoundUnlocker System-Wide Audio Engine Setup Helper
.DESCRIPTION
    Configures Equalizer APO for zero-latency system-wide 600% Windows audio boosting
    using least-privilege permissions:
      1. Guides downloading Equalizer APO (if missing) from the official SourceForge release
      2. Adds `Include: soundunlocker.txt` to Equalizer APO's config.txt while elevated
         and grants ONLY the invoking Windows user modify access to soundunlocker.txt
         (leaving Program Files\EqualizerAPO\config and config.txt admin-only)
      3. Installs SoundUnlockerDSP.dll (our custom 64-bit Anti-Clip Lookahead Limiter VST2 plugin)
         with read-and-execute permissions only
      4. Opens Equalizer APO Configurator so you can check your Headphones / Speakers
#>
param(
    [ValidateSet("InstallAll", "FixPermissions", "InstallVst", "OpenConfigurator")]
    [string]$Action = "InstallAll",
    [ValidatePattern('^$|^S-1-5-21(-\d+){4,}$')]
    [string]$TargetSid = ""
)

$ErrorActionPreference = "Stop"

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Format-Win32Arg([string]$Value) {
    # Escape backslashes and embedded double-quotes for CreateProcess without PowerShell expansion
    $escaped = $Value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

function Test-LocalSafePath([string]$PathValue) {
    if ([string]::IsNullOrWhiteSpace($PathValue)) { return $false }
    if ($PathValue -notmatch '^[A-Za-z]:\\') { return $false }
    return (Test-Path -LiteralPath $PathValue -PathType Container)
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
    if (-not (Test-LocalSafePath $install) -and (Test-LocalSafePath "C:\Program Files\EqualizerAPO")) {
        $install = "C:\Program Files\EqualizerAPO"
    }
    if (-not (Test-LocalSafePath $config) -and (Test-LocalSafePath $install)) {
        $candidate = Join-Path $install "config"
        if (Test-LocalSafePath $candidate) {
            $config = $candidate
        }
    }
    if (-not (Test-LocalSafePath $install)) { $install = $null }
    if (-not (Test-LocalSafePath $config)) { $config = $null }
    return @{ InstallPath = $install; ConfigPath = $config }
}

function Resolve-TargetSid([string]$RequestedSid) {
    if ($RequestedSid -and ($RequestedSid -match '^S-1-5-21(-\d+){4,}$')) {
        return New-Object System.Security.Principal.SecurityIdentifier($RequestedSid)
    }
    return [Security.Principal.WindowsIdentity]::GetCurrent().User
}

function Ensure-MainConfigInclude([string]$configPath) {
    $mainCfg = Join-Path $configPath "config.txt"
    $existing = ""
    if (Test-Path -LiteralPath $mainCfg -PathType Leaf) {
        $existing = [System.IO.File]::ReadAllText($mainCfg, [System.Text.UTF8Encoding]::new($false))
    }

    $hasInclude = $false
    foreach ($rawLine in ($existing -split "`r?`n")) {
        $clean = $rawLine.TrimStart([char]0xFEFF).Trim()
        if ($clean.ToLowerInvariant() -eq "include: soundunlocker.txt") {
            $hasInclude = $true
            break
        }
    }

    if (-not $hasInclude) {
        $updated = $existing
        if ($updated.Length -gt 0 -and -not $updated.EndsWith("`n")) {
            $updated += "`r`n"
        }
        $updated += "Include: soundunlocker.txt`r`n"
        [System.IO.File]::WriteAllText($mainCfg, $updated, [System.Text.UTF8Encoding]::new($false))
    }
}

function Grant-ConfigPermissions([string]$configPath, [string]$requestedSid) {
    if (-not (Test-LocalSafePath $configPath)) {
        Write-Warning "Equalizer APO config folder not found yet."
        return $false
    }

    $sid = Resolve-TargetSid $requestedSid

    # Keep config\ and config.txt admin-only; add Include: soundunlocker.txt while elevated
    Ensure-MainConfigInclude $configPath

    $targetFile = Join-Path $configPath "soundunlocker.txt"
    if (-not (Test-Path -LiteralPath $targetFile -PathType Leaf)) {
        [System.IO.File]::WriteAllText(
            $targetFile,
            "# Managed automatically by SoundUnlocker`r`n# Neutral (100% / 0.0 dB)`r`n",
            [System.Text.UTF8Encoding]::new($false)
        )
    }

    Write-Host "Granting your Windows account ($($sid.Value)) modify access ONLY to: $targetFile" -ForegroundColor Cyan
    $acl = Get-Acl -LiteralPath $targetFile
    $userRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        $sid,
        [System.Security.AccessControl.FileSystemRights]::Modify,
        [System.Security.AccessControl.AccessControlType]::Allow
    )
    $svcRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "NT AUTHORITY\LOCAL SERVICE",
        [System.Security.AccessControl.FileSystemRights]::Read,
        [System.Security.AccessControl.AccessControlType]::Allow
    )
    $acl.SetAccessRule($userRule)
    $acl.SetAccessRule($svcRule)
    Set-Acl -LiteralPath $targetFile -AclObject $acl
    Write-Host "OK: SoundUnlocker can now update soundunlocker.txt live without admin prompts." -ForegroundColor Green
    return $true
}

function Install-VstPlugin([string]$installPath) {
    if (-not (Test-LocalSafePath $installPath)) {
        Write-Warning "Equalizer APO is not installed yet. Install Equalizer APO first."
        return $false
    }

    $candidates = @(
        (Join-Path $PSScriptRoot "SoundUnlockerDSP.dll"),
        (Join-Path $PSScriptRoot "..\build\SoundUnlockerDSP.dll")
    )
    $srcDll = $candidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
    if (-not $srcDll) {
        Write-Warning "SoundUnlockerDSP.dll not found next to setup script."
        return $false
    }

    $vstDir = Join-Path $installPath "VSTPlugins"
    if (-not (Test-Path -LiteralPath $vstDir -PathType Container)) {
        New-Item -ItemType Directory -Path $vstDir -Force | Out-Null
    }
    $dstDll = Join-Path $vstDir "SoundUnlockerDSP.dll"
    Copy-Item -LiteralPath $srcDll -Destination $dstDll -Force

    # Ensure audiodg.exe (LOCAL SERVICE) and Users can read & execute the DLL (read-only)
    $acl = Get-Acl -LiteralPath $dstDll
    $rxRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "BUILTIN\Users",
        [System.Security.AccessControl.FileSystemRights]::ReadAndExecute,
        [System.Security.AccessControl.AccessControlType]::Allow
    )
    $svcRule = New-Object System.Security.AccessControl.FileSystemAccessRule(
        "NT AUTHORITY\LOCAL SERVICE",
        [System.Security.AccessControl.FileSystemRights]::ReadAndExecute,
        [System.Security.AccessControl.AccessControlType]::Allow
    )
    $acl.SetAccessRule($rxRule)
    $acl.SetAccessRule($svcRule)
    Set-Acl -LiteralPath $dstDll -AclObject $acl

    Write-Host "OK: Installed Anti-Clip Limiter VST to: $dstDll" -ForegroundColor Green
    return $true
}

Write-Host "===============================================" -ForegroundColor Cyan
Write-Host "  SoundUnlocker - System Audio Engine Setup" -ForegroundColor Cyan
Write-Host "===============================================" -ForegroundColor Cyan
Write-Host ""

if (-not (Test-IsAdmin)) {
    # Capture the invoking non-admin user's SID before UAC elevation
    if ([string]::IsNullOrEmpty($TargetSid)) {
        $currentSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        if ($currentSid -match '^S-1-5-21(-\d+){4,}$') {
            $TargetSid = $currentSid
        }
    }

    Write-Host "Requesting Administrator elevation for setup..." -ForegroundColor Yellow
    $psExe = Join-Path $env:SystemRoot "System32\WindowsPowerShell\v1.0\powershell.exe"
    $elevArgs = @(
        '-NoProfile',
        '-ExecutionPolicy', 'Bypass',
        '-File', (Format-Win32Arg $PSCommandPath),
        '-Action', $Action
    )
    if ($TargetSid) {
        $elevArgs += @('-TargetSid', $TargetSid)
    }
    Start-Process -FilePath $psExe -Verb RunAs -ArgumentList $elevArgs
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

    Grant-ConfigPermissions $paths.ConfigPath $TargetSid | Out-Null
    Install-VstPlugin $paths.InstallPath | Out-Null

    $cfgExe = Join-Path $paths.InstallPath "Configurator.exe"
    if (Test-Path -LiteralPath $cfgExe -PathType Leaf) {
        Write-Host ""
        Write-Host "Launching Equalizer APO Configurator..." -ForegroundColor Cyan
        Write-Host "-> Check the box next to your Speakers / Headphones, click OK, and reboot if prompted." -ForegroundColor Yellow
        Start-Process -FilePath $cfgExe
    }
}
elseif ($Action -eq "FixPermissions") {
    Grant-ConfigPermissions $paths.ConfigPath $TargetSid | Out-Null
}
elseif ($Action -eq "InstallVst") {
    Install-VstPlugin $paths.InstallPath | Out-Null
}
elseif ($Action -eq "OpenConfigurator") {
    $cfgExe = if ($paths.InstallPath) { Join-Path $paths.InstallPath "Configurator.exe" } else { $null }
    if ($cfgExe -and (Test-Path -LiteralPath $cfgExe -PathType Leaf)) {
        Start-Process -FilePath $cfgExe
    } else {
        Write-Warning "Equalizer APO Configurator.exe not found."
    }
}

Write-Host ""
Write-Host "Done! Return to SoundUnlocker and click 'Re-check'." -ForegroundColor Green
Start-Sleep -Seconds 2
