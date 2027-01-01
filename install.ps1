<#
.SYNOPSIS
Installs the ScoreTracker plugin and Viewer for the current user.
.DESCRIPTION
Close VPX and ScoreTracker Viewer before installing. The installer uses the latest
published GitHub release unless you pass -Version. Supports Windows x64.
.PARAMETER Version
A published release version such as 1.0.0.
.PARAMETER VpxPrefs
The directory where this VPX installation reads its plugins and preferences.
.PARAMETER VpxIni
The VPX global INI file, if it is outside the preferences directory.
#>
[CmdletBinding()]
param(
    [string]$Version,
    [string]$VpxPrefs,
    [string]$VpxIni
)

$ErrorActionPreference = 'Stop'
$repoUrl = 'https://github.com/herrmirto/vpx-scoretracker-plugin'
$platform = 'windows-x64'

$architecture = $env:PROCESSOR_ARCHITECTURE
if ($env:PROCESSOR_ARCHITEW6432) {
    $architecture = $env:PROCESSOR_ARCHITEW6432
}
if ($architecture -ne 'AMD64' -or !$env:APPDATA -or !$env:LOCALAPPDATA) {
    throw 'This installer requires Windows x64.'
}

if (!$VpxPrefs) {
    $prefsRoot = Join-Path $env:APPDATA 'VPinballX'
    $candidates = @()
    if (Test-Path -LiteralPath $prefsRoot -PathType Container) {
        $candidates = @(Get-ChildItem -LiteralPath $prefsRoot -Directory | Where-Object {
            $_.Name -match '^[0-9]+\.[0-9]+$' -and
                ($VpxIni -or (Test-Path -LiteralPath (Join-Path $_.FullName 'VPinballX.ini') -PathType Leaf))
        })
    }
    if ($candidates.Count -gt 0) {
        # Each VPX version has its own folder (10.8, 10.9...). Use the newest one.
        $VpxPrefs = ($candidates | Sort-Object { [version]$_.Name } | Select-Object -Last 1).FullName
    } elseif (Test-Path -LiteralPath $prefsRoot -PathType Container) {
        $VpxPrefs = $prefsRoot
    }
}
if (!$VpxPrefs -or !(Test-Path -LiteralPath $VpxPrefs -PathType Container)) {
    throw 'VPX preferences folder not found. Open VPX once or use -VpxPrefs.'
}
$VpxPrefs = (Get-Item -LiteralPath $VpxPrefs).FullName
if (!$VpxIni) {
    $VpxIni = Join-Path $VpxPrefs 'VPinballX.ini'
}
if (!(Test-Path -LiteralPath $VpxIni -PathType Leaf)) {
    throw "Use -VpxIni to point to an existing VPX INI file: $VpxIni"
}
$iniFile = Get-Item -LiteralPath $VpxIni
if ($iniFile.Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw "Use -VpxIni to point to the target of the INI link: $VpxIni"
}
$VpxIni = $iniFile.FullName

if (!$Version) {
    $releaseUrl = 'https://api.github.com/repos/herrmirto/vpx-scoretracker-plugin/releases/latest'
    $Version = (Invoke-RestMethod -UseBasicParsing -Uri $releaseUrl).tag_name
}
if ($Version -cnotmatch '^v?[0-9]+\.[0-9]+\.[0-9]+$') {
    throw "Invalid release version: $Version"
}
$Version = $Version.TrimStart('v')
$tag = "v$Version"

function Get-VerifiedArchive {
    param([string]$Name)

    $file = Join-Path $temp $Name
    $checksum = "$file.sha256"
    $url = "$repoUrl/releases/download/$tag/$Name"
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $file
    Invoke-WebRequest -UseBasicParsing -Uri "$url.sha256" -OutFile $checksum
    $expected = ([IO.File]::ReadAllText($checksum) -split '\s+', 2)[0]
    if ($expected -notmatch '^[0-9a-f]{64}$') {
        throw "Invalid checksum for $Name."
    }
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $expected) {
        throw "SHA-256 mismatch for $Name."
    }
    $file
}

function Get-EnabledIni {
    param([string]$Contents)

    $newline = [Environment]::NewLine
    if ($Contents -match '\r?\n') {
        $newline = $Matches[0]
    }
    $pattern = '(?ims)^(?<header>[ \t]*\[[ \t]*Plugin\.ScoreTracker[ \t]*\][^\r\n\];]*(?:;[^\r\n]*)?(?:\r?\n|\z))(?<body>.*?)(?=^[ \t]*\[|\z)'
    $enable = '(?im)^(?<key>[ \t]*Enable[ \t]*=[ \t]*)[^;\r\n]*(?<comment>;[^\r\n]*)?(?=\r?$)'
    if ([regex]::IsMatch($Contents, $pattern)) {
        return [regex]::Replace($Contents, $pattern, {
            param($section)

            $header = $section.Groups['header'].Value
            $body = $section.Groups['body'].Value
            if ([regex]::IsMatch($body, $enable)) {
                return $header + [regex]::Replace($body, $enable, {
                    param($setting)

                    $comment = $setting.Groups['comment'].Value
                    if ($comment) {
                        $comment += $newline
                    }
                    return $comment + $setting.Groups['key'].Value + '1'
                })
            }
            $sectionText = $header + $body
            if (!$sectionText.EndsWith("`n")) {
                $sectionText += $newline
            }
            return $sectionText + 'Enable = 1' + $newline
        })
    }
    if ($Contents.Length) {
        if (!$Contents.EndsWith("`n")) {
            $Contents += $newline
        }
        $Contents += $newline
    }
    $Contents + '[Plugin.ScoreTracker]' + $newline + 'Enable = 1' + $newline
}

function Add-StagedItem {
    param([string]$Target, [string]$Parent)

    $stage = Join-Path $Parent ('.scoretracker-install.' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $stage | Out-Null
    $change = @{
        Stage = $stage
        Target = $Target
        New = (Join-Path $stage 'new')
        Previous = (Join-Path $stage 'previous')
        Installing = $false
    }
    $changes.Add($change)
    $change
}

# A program that has just closed, or an antivirus, can keep files busy for a few seconds.
function Move-Installed {
    param([string]$From, [string]$To)

    for ($attempt = 1; ; $attempt++) {
        try {
            Move-Item -LiteralPath $From -Destination $To
            return
        } catch {
            if ($attempt -eq 10) {
                throw
            }
            Start-Sleep -Milliseconds 500
        }
    }
}

$temp = Join-Path ([IO.Path]::GetTempPath()) ('scoretracker-install.' + [guid]::NewGuid().ToString('N'))
$changes = [System.Collections.Generic.List[hashtable]]::new()
$lock = $null
$committed = $false
try {
    New-Item -ItemType Directory -Path $temp | Out-Null
    Write-Host "Downloading ScoreTracker $Version for $platform..."
    $archive = Get-VerifiedArchive "scoretracker-$Version-$platform.zip"
    $extract = Join-Path $temp 'files'
    Expand-Archive -LiteralPath $archive -DestinationPath $extract
    $source = Join-Path $extract 'scoretracker'
    foreach ($file in 'plugin.cfg', 'plugin-scoretracker64.dll', 'viewer\ScoreTracker.exe') {
        if (!(Test-Path -LiteralPath (Join-Path $source $file) -PathType Leaf)) {
            throw "Invalid archive layout: $file is missing."
        }
    }

    $plugins = Join-Path $VpxPrefs 'plugins'
    [IO.Directory]::CreateDirectory($plugins) | Out-Null
    $lockPath = Join-Path $plugins '.scoretracker-install.lock'
    try {
        New-Item -ItemType Directory -Path $lockPath | Out-Null
    } catch {
        throw "Could not lock the installation. Check $lockPath. $_"
    }
    $lock = $lockPath

    # Keep staged items and backups on the destination filesystem for atomic renames.
    $plugin = Join-Path $plugins 'scoretracker'
    $change = Add-StagedItem $plugin $plugins
    Copy-Item -LiteralPath $source -Destination $change.New -Recurse

    # The plugins folder is hard to reach, so the Viewer gets a shortcut in the Start menu.
    $viewerExe = Join-Path $plugin 'viewer\ScoreTracker.exe'
    $startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
    [IO.Directory]::CreateDirectory($startMenu) | Out-Null
    $shortcutFile = Join-Path $startMenu 'ScoreTracker.lnk'
    if (!(Test-Path -LiteralPath $shortcutFile) -or
        (New-Object -ComObject WScript.Shell).CreateShortcut($shortcutFile).TargetPath -ne $viewerExe) {
        $newShortcut = Join-Path $temp 'ScoreTracker.lnk'
        $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($newShortcut)
        $shortcut.TargetPath = $viewerExe
        $shortcut.WorkingDirectory = $env:USERPROFILE
        $shortcut.Save()
        $change = Add-StagedItem $shortcutFile $startMenu
        Copy-Item -LiteralPath $newShortcut -Destination $change.New
    }

    # Up to version 1.1.0 the Viewer was here.
    $programs = Join-Path $env:LOCALAPPDATA 'Programs'
    $oldViewer = Join-Path $programs 'ScoreTracker'
    if (Test-Path -LiteralPath (Join-Path $oldViewer 'ScoreTracker.exe') -PathType Leaf) {
        Add-StagedItem $oldViewer $programs | Out-Null
    }

    # Preserve the original bytes, including a possible UTF-8 BOM and non-ASCII settings.
    $encoding = [Text.Encoding]::GetEncoding(28591)
    $original = $encoding.GetString([IO.File]::ReadAllBytes($VpxIni))
    if ($original.Contains([char]0)) {
        throw 'VPX INI uses an unsupported encoding.'
    }
    $bom = $encoding.GetString([byte[]]@(0xEF, 0xBB, 0xBF))
    $enabled = if ($original.StartsWith($bom, [StringComparison]::Ordinal)) {
        $bom + (Get-EnabledIni $original.Substring($bom.Length))
    } else {
        Get-EnabledIni $original
    }
    if ($enabled -cne $original) {
        $change = Add-StagedItem $VpxIni (Split-Path -Parent $VpxIni)
        [IO.File]::WriteAllBytes($change.New, $encoding.GetBytes($enabled))
    }

    foreach ($change in $changes) {
        if (Test-Path -LiteralPath $change.Target) {
            Move-Installed $change.Target $change.Previous
        }
        if (Test-Path -LiteralPath $change.New) {
            $change.Installing = $true
            Move-Installed $change.New $change.Target
        }
    }
    $committed = $true
    if ($env:ST_VIEWER) {
        $env:ST_VIEWER = $viewerExe # What version 1.1.0 opens after updating.
    }

    Write-Host "Plugin: $plugin"
    Write-Host "VPX INI: $VpxIni"
    Write-Host "Viewer: $viewerExe"
    Write-Host "Open the Viewer with: & '$($viewerExe.Replace("'", "''"))'"
} finally {
    for ($index = $changes.Count - 1; $index -ge 0; $index--) {
        $change = $changes[$index]
        try {
            if (!$committed -and $change.Installing -and !(Test-Path -LiteralPath $change.New)) {
                Move-Item -LiteralPath $change.Target -Destination $change.New
            }
            if (!$committed -and (Test-Path -LiteralPath $change.Previous)) {
                Move-Item -LiteralPath $change.Previous -Destination $change.Target
            }
            if (Test-Path -LiteralPath $change.Previous) {
                Write-Host "Backup: $($change.Previous)"
            } else {
                Remove-Item -LiteralPath $change.Stage -Recurse -Force
            }
        } catch {
            Write-Warning "Could not clean up $($change.Target). Check $($change.Stage). $_"
        }
    }
    if ($lock) {
        Remove-Item -LiteralPath $lock -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}

# Show where the Viewer is.
if ([Environment]::UserInteractive -and !$env:CI) {
    $message = "ScoreTracker $Version is installed.`n`nThe Viewer, which shows your scores, is in the Start menu: ScoreTracker"
    try {
        # 0x10040: OK button, information icon, in front of other windows.
        (New-Object -ComObject WScript.Shell).Popup($message, 0, 'ScoreTracker', 0x10040) | Out-Null
    } catch {
        Write-Warning "Could not show the installation message. $_"
    }
}
