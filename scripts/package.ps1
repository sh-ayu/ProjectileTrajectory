# Builds release/ProjectileTrajectory-client-windows-x64.zip from the release DLL,
# root manifest.json, modmenu.json, icon, docs and optional LICENSE/CHANGELOG.
# Runs layout/version checks, then verifies the archive with verify-package.ps1.
[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$modName = "ProjectileTrajectory"
$dllName = "$modName.dll"
$assetName = "$modName-client-windows-x64.zip"
$versionPattern = '^\d+\.\d+\.\d+$'

function Fail([string]$message) {
    throw "package: $message"
}

function Get-Sha256([string]$path) {
    return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-JsonField($object, [string]$name) {
    if ($null -eq $object) { return $null }
    $property = $object.PSObject.Properties[$name]
    if ($null -eq $property) { return $null }
    return $property.Value
}

function Assert-PeX64([string]$path) {
    $bytes = [System.IO.File]::ReadAllBytes($path)
    if ($bytes.Length -lt 0x40) { Fail "DLL is too small to be a PE file: $path" }
    if ($bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { Fail "DLL has no MZ header: $path" }
    $pe = [System.BitConverter]::ToInt32($bytes, 0x3C)
    if ($pe -lt 0 -or ($pe + 6) -gt $bytes.Length) { Fail "DLL has an invalid PE header offset: $path" }
    if ($bytes[$pe] -ne 0x50 -or $bytes[$pe + 1] -ne 0x45 -or $bytes[$pe + 2] -ne 0 -or $bytes[$pe + 3] -ne 0) {
        Fail "DLL has no PE signature: $path"
    }
    $machine = [System.BitConverter]::ToUInt16($bytes, $pe + 4)
    if ($machine -ne 0x8664) {
        Fail ("expected an x64 DLL (machine 0x8664), got 0x{0:X4}: {1}" -f $machine, $path)
    }
}

# --- Validate root metadata ------------------------------------------------
$manifestPath = Join-Path $root "manifest.json"
$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
$version = [string](Get-JsonField $manifest "version")
if ($version -notmatch $versionPattern) { Fail "manifest.json version must be x.y.z (got '$version')" }
if ((Get-JsonField $manifest "name") -cne $modName) { Fail "manifest.json name must be $modName" }
if ((Get-JsonField $manifest "entry") -cne $dllName) { Fail "manifest.json entry must be $dllName" }
if ((Get-JsonField $manifest "type") -cne "native") { Fail "manifest.json type must be native" }
if ((Get-JsonField $manifest "platform") -cne "client") { Fail "manifest.json platform must be client" }
if ([string]::IsNullOrWhiteSpace([string](Get-JsonField $manifest "description"))) {
    Fail "manifest.json description must not be empty"
}

$lipPath = Join-Path $root "lip.toml"
$lip = Get-Content -LiteralPath $lipPath -Raw -Encoding UTF8
$lipVersion = [regex]::Match($lip, '(?m)^\s*version\s*=\s*"([^"]+)"\s*$')
if (-not $lipVersion.Success) { Fail "lip.toml has no version" }
if ($lipVersion.Groups[1].Value -ne $version) {
    Fail "lip.toml version '$($lipVersion.Groups[1].Value)' != manifest.json version '$version'"
}
if ($lip -notmatch ('(?m)^\s*id\s*=\s*"github\.com/sh-ayu/' + [regex]::Escape($modName) + '"\s*$')) {
    Fail "lip.toml id must be github.com/sh-ayu/$modName"
}
if ($lip -notmatch ('(?m)^\s*side\s*=\s*"client"\s*$')) { Fail "lip.toml must declare side = client" }
if ($lip -notmatch ('(?m)^\s*platform\s*=\s*"win-x64"\s*$')) { Fail "lip.toml must declare platform = win-x64" }
if ($lip -notmatch [regex]::Escape($assetName)) { Fail "lip.toml asset URL must reference $assetName" }

$xmakePath = Join-Path $root "xmake.lua"
if (Test-Path -LiteralPath $xmakePath -PathType Leaf) {
    $xmake = Get-Content -LiteralPath $xmakePath -Raw -Encoding UTF8
    $xmakeVersion = [regex]::Match($xmake, 'modVersion\s*=\s*"([^"]+)"')
    if (-not $xmakeVersion.Success) { Fail "xmake.lua has no modVersion" }
    if ($xmakeVersion.Groups[1].Value -ne $version) {
        Fail "xmake.lua modVersion '$($xmakeVersion.Groups[1].Value)' != manifest.json version '$version'"
    }
}

$modmenuPath = Join-Path $root "modmenu.json"
if (-not (Test-Path -LiteralPath $modmenuPath -PathType Leaf)) { Fail "missing modmenu.json" }
$modmenu = Get-Content -LiteralPath $modmenuPath -Raw -Encoding UTF8 | ConvertFrom-Json
$modmenuIcon = [string](Get-JsonField $modmenu "icon")
$iconPath = $null
$iconName = $null
if (-not [string]::IsNullOrWhiteSpace($modmenuIcon)) {
    if ([System.IO.Path]::GetFileName($modmenuIcon) -ne $modmenuIcon) {
        Fail "modmenu.json icon must be a plain file name: $modmenuIcon"
    }
    $iconName = $modmenuIcon
    $iconPath = Join-Path (Join-Path $root "assets") $iconName
    if (-not (Test-Path -LiteralPath $iconPath -PathType Leaf)) {
        Fail "modmenu.json icon is missing on disk: $iconPath"
    }
}

# --- Validate release DLL --------------------------------------------------
$dllPath = Join-Path $root "bin\$modName\$dllName"
if (-not (Test-Path -LiteralPath $dllPath -PathType Leaf)) {
    Fail "missing release DLL: $dllPath (run xmake build first)"
}
Assert-PeX64 $dllPath

$binManifest = Join-Path $root "bin\$modName\manifest.json"
if (Test-Path -LiteralPath $binManifest -PathType Leaf) {
    try {
        $binVersion = [string](Get-JsonField (Get-Content -LiteralPath $binManifest -Raw -Encoding UTF8 | ConvertFrom-Json) "version")
        if ($binVersion -ne $version) {
            Write-Warning "bin/$modName/manifest.json version '$binVersion' differs from root '$version'; the zip uses the root manifest. Rebuild to refresh bin/."
        }
    } catch {
        Write-Warning "Could not read bin/$modName/manifest.json; the zip uses the root manifest."
    }
}

# --- Collect package files -------------------------------------------------
$files = [ordered]@{}
$files[$dllName] = $dllPath
$files["manifest.json"] = $manifestPath
$files["modmenu.json"] = $modmenuPath
if ($iconName) { $files[$iconName] = $iconPath }
foreach ($doc in @("README.md", "README.ja.md")) {
    $path = Join-Path $root $doc
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { Fail "missing $doc" }
    if ((Get-Item -LiteralPath $path).Length -eq 0) { Fail "$doc is empty" }
    $files[$doc] = $path
}
foreach ($optional in @("LICENSE", "CHANGELOG.md")) {
    $path = Join-Path $root $optional
    if (Test-Path -LiteralPath $path -PathType Leaf) { $files[$optional] = $path }
}

# --- Build zip atomically --------------------------------------------------
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$releaseDir = Join-Path $root "release"
if (-not (Test-Path -LiteralPath $releaseDir -PathType Container)) {
    New-Item -ItemType Directory -Path $releaseDir -Force | Out-Null
}
$zipPath = Join-Path $releaseDir $assetName
$stagingZip = Join-Path $releaseDir ([System.IO.Path]::GetRandomFileName())
try {
    $archive = [System.IO.Compression.ZipFile]::Open($stagingZip, "Create")
    try {
        foreach ($key in $files.Keys) {
            $entryName = "$modName/$key"
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $archive, $files[$key], $entryName, "Optimal"
            ) | Out-Null
        }
    } finally {
        $archive.Dispose()
    }
    Move-Item -LiteralPath $stagingZip -Destination $zipPath -Force
} finally {
    if (Test-Path -LiteralPath $stagingZip) {
        Remove-Item -LiteralPath $stagingZip -Force
    }
}

$zipSize = (Get-Item -LiteralPath $zipPath).Length
Write-Host "Packaged: $zipPath ($zipSize bytes)"
Write-Host ("SHA256: {0}" -f (Get-Sha256 $zipPath))

$verifyScript = Join-Path $PSScriptRoot "verify-package.ps1"
if (-not (Test-Path -LiteralPath $verifyScript -PathType Leaf)) { Fail "missing verify-package.ps1" }
$powerShell = (Get-Process -Id $PID).Path
& $powerShell -NoProfile -ExecutionPolicy Bypass -File $verifyScript -ZipPath $zipPath
if ($LASTEXITCODE -ne 0) { Fail "verify-package.ps1 failed with exit code $LASTEXITCODE" }
exit 0
