# Verifies a ProjectileTrajectory Windows release zip without modifying it.
# Checks layout, required files, manifest/version consistency, modmenu.json
# wiring, x64 PE DLL, and source-file parity with this checkout.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ZipPath,
    [switch]$NoSourceCrossCheck
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$modName = "ProjectileTrajectory"
$dllName = "$modName.dll"
$root = Split-Path -Parent $PSScriptRoot
$failures = New-Object 'System.Collections.Generic.List[string]'
$versionPattern = '^\d+\.\d+\.\d+$'

function Add-Failure([string]$message) {
    [void]$failures.Add($message)
}

function Check([bool]$condition, [string]$message) {
    if (-not $condition) { Add-Failure $message }
}

function Get-JsonField($object, [string]$name) {
    if ($null -eq $object) { return $null }
    $property = $object.PSObject.Properties[$name]
    if ($null -eq $property) { return $null }
    return $property.Value
}

function Get-Sha256Bytes([byte[]]$bytes) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        return ([System.BitConverter]::ToString($sha.ComputeHash($bytes))).Replace("-", "").ToLowerInvariant()
    } finally {
        $sha.Dispose()
    }
}

function Get-Sha256File([string]$path) {
    return (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-PeX64Error([byte[]]$bytes) {
    if ($bytes.Length -lt 0x40) { return "DLL is too small to be a PE file" }
    if ($bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { return "DLL has no MZ header" }
    $pe = [System.BitConverter]::ToInt32($bytes, 0x3C)
    if ($pe -lt 0 -or ($pe + 6) -gt $bytes.Length) { return "DLL has an invalid PE header offset" }
    if ($bytes[$pe] -ne 0x50 -or $bytes[$pe + 1] -ne 0x45 -or $bytes[$pe + 2] -ne 0 -or $bytes[$pe + 3] -ne 0) {
        return "DLL has no PE signature"
    }
    $machine = [System.BitConverter]::ToUInt16($bytes, $pe + 4)
    if ($machine -ne 0x8664) { return ("DLL is not x64 (machine 0x{0:X4})" -f $machine) }
    return $null
}

function Read-ZipBytes($entry) {
    $stream = $entry.Open()
    $memory = New-Object System.IO.MemoryStream
    try {
        $stream.CopyTo($memory)
        return $memory.ToArray()
    } finally {
        $memory.Dispose()
        $stream.Dispose()
    }
}

function Read-ZipText($entry) {
    $stream = $entry.Open()
    $reader = New-Object System.IO.StreamReader($stream, [System.Text.Encoding]::UTF8)
    try {
        return $reader.ReadToEnd()
    } finally {
        $reader.Dispose()
        $stream.Dispose()
    }
}

function Compare-SourceHash([string]$label, [string]$entryName, [string]$sourcePath, [hashtable]$hashes) {
    if (-not $hashes.ContainsKey($entryName)) { return }
    if (-not (Test-Path -LiteralPath $sourcePath -PathType Leaf)) { return }
    $sourceHash = Get-Sha256File $sourcePath
    if ($sourceHash -ne $hashes[$entryName]) {
        Add-Failure "$label does not match current source file: $sourcePath"
    }
}

if (-not (Test-Path -LiteralPath $ZipPath -PathType Leaf)) {
    Write-Host "FAIL: zip not found: $ZipPath"
    exit 1
}
$fullZip = (Resolve-Path -LiteralPath $ZipPath).Path
$names = @()
$hashes = @{}
$version = $null
$iconName = $null

Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = $null
try {
    $archive = [System.IO.Compression.ZipFile]::OpenRead($fullZip)
    $entries = @($archive.Entries | Where-Object { $_.FullName -ne "" })
    $names = @($entries | ForEach-Object { $_.FullName })

    Check ($names.Count -gt 0) "archive has no files"

    # Entry names: flat files directly under ProjectileTrajectory/ with / separators.
    $seen = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::Ordinal)
    foreach ($name in $names) {
        if (-not $seen.Add($name)) { Add-Failure "duplicate entry: $name" }
        if ($name -match '\\') { Add-Failure "entry uses backslash separators: $name" }
        if ($name.StartsWith('/')) { Add-Failure "entry has a leading slash: $name" }
        if ($name -match '(^|/)\.\.(/|$)') { Add-Failure "entry has a traversal segment: $name" }
        if ($name -ceq "$modName/config/config.json") {
            Add-Failure "config/config.json must not be packaged (it is created on first launch)"
        }
        if ($name -notmatch ('^' + [regex]::Escape($modName) + '/[A-Za-z0-9._-]+$')) {
            Add-Failure "unexpected entry (expected a flat file under $modName/): $name"
        }
    }

    $required = @(
        "$modName/$dllName",
        "$modName/manifest.json",
        "$modName/modmenu.json",
        "$modName/README.md",
        "$modName/README.ja.md"
    )
    foreach ($name in $required) {
        if ($names -notcontains $name) { Add-Failure "missing required entry: $name" }
    }

    foreach ($name in $names) {
        $entry = $archive.GetEntry($name)
        if ($null -ne $entry) {
            $hashes[$name] = Get-Sha256Bytes (Read-ZipBytes $entry)
        }
    }

    # --- manifest.json -----------------------------------------------------
    $manifest = $null
    if ($hashes.ContainsKey("$modName/manifest.json")) {
        try {
            $manifestText = Read-ZipText ($archive.GetEntry("$modName/manifest.json"))
            $manifest = $manifestText | ConvertFrom-Json
            if ($manifest -isnot [System.Management.Automation.PSCustomObject]) {
                Add-Failure "manifest.json must be a JSON object"
                $manifest = $null
            }
        } catch {
            Add-Failure "manifest.json is not valid JSON: $($_.Exception.Message)"
        }
    }
    if ($null -ne $manifest) {
        $version = [string](Get-JsonField $manifest "version")
        Check ((Get-JsonField $manifest "name") -ceq $modName) "manifest.json name must be $modName"
        Check ((Get-JsonField $manifest "entry") -ceq $dllName) "manifest.json entry must be $dllName"
        Check ((Get-JsonField $manifest "type") -ceq "native") "manifest.json type must be native"
        Check ((Get-JsonField $manifest "platform") -ceq "client") "manifest.json platform must be client"
        Check (-not [string]::IsNullOrWhiteSpace([string](Get-JsonField $manifest "description"))) "manifest.json description is empty"
        Check ($version -match $versionPattern) "manifest.json version is not x.y.z: '$version'"
    }

    # --- modmenu.json ------------------------------------------------------
    $modmenu = $null
    if ($hashes.ContainsKey("$modName/modmenu.json")) {
        try {
            $modmenuText = Read-ZipText ($archive.GetEntry("$modName/modmenu.json"))
            $modmenu = $modmenuText | ConvertFrom-Json
            if ($modmenu -isnot [System.Management.Automation.PSCustomObject]) {
                Add-Failure "modmenu.json must be a JSON object"
                $modmenu = $null
            }
        } catch {
            Add-Failure "modmenu.json is not valid JSON: $($_.Exception.Message)"
        }
    }
    if ($null -ne $modmenu) {
        $iconValue = Get-JsonField $modmenu "icon"
        if ($null -ne $iconValue -and -not [string]::IsNullOrWhiteSpace([string]$iconValue)) {
            $iconName = [string]$iconValue
            if ([System.IO.Path]::GetFileName($iconName) -ne $iconName) {
                Add-Failure "modmenu.json icon must be a plain file name: $iconName"
                $iconName = $null
            } elseif ($names -notcontains "$modName/$iconName") {
                Add-Failure "modmenu.json references icon '$iconName' but $modName/$iconName is missing"
            }
        }
        $badges = Get-JsonField $modmenu "badges"
        $badgeList = if ($null -ne $badges) { @($badges) } else { @() }
        Check ($badgeList -contains "client") "modmenu.json badges must include client"

        $config = Get-JsonField $modmenu "config"
        $rawFiles = if ($null -ne $config) { Get-JsonField $config "files" } else { $null }
        $configFiles = if ($null -ne $rawFiles) { @($rawFiles) } else { @() }
        $configFile = $null
        foreach ($file in $configFiles) {
            if ($null -eq $file) { continue }
            if ([string](Get-JsonField $file "path") -ceq "config/config.json") {
                $configFile = $file
                break
            }
        }
        if ($null -eq $configFile) {
            Add-Failure "modmenu.json has no config file entry for config/config.json"
        } else {
            Check ((Get-JsonField $configFile "listedOnly") -eq $true) "modmenu.json config/config.json must set listedOnly=true"
            Check ((Get-JsonField $configFile "restartRequired") -eq $false) "modmenu.json config/config.json must set restartRequired=false"
            $keys = New-Object 'System.Collections.Generic.List[string]'
            $rawSections = Get-JsonField $configFile "sections"
            $sections = if ($null -ne $rawSections) { @($rawSections) } else { @() }
            foreach ($section in $sections) {
                if ($null -eq $section) { continue }
                $rawOptions = Get-JsonField $section "options"
                $options = if ($null -ne $rawOptions) { @($rawOptions) } else { @() }
                foreach ($option in $options) {
                    if ($null -eq $option) { continue }
                    $key = Get-JsonField $option "key"
                    if ($null -ne $key -and [string]$key -ne "") { $keys.Add([string]$key) }
                }
            }
            foreach ($key in @("enabled", "pearl", "pearlTime", "bow", "trident")) {
                Check ($keys.Contains($key)) "modmenu.json config options missing key: $key"
            }
        }
    }

    # Expected icon is allowed next to optional license/changelog files.
    $allowed = New-Object 'System.Collections.Generic.List[string]'
    foreach ($name in $required) { $allowed.Add($name) }
    $allowed.Add("$modName/LICENSE")
    $allowed.Add("$modName/CHANGELOG.md")
    if ($null -ne $iconName) { $allowed.Add("$modName/$iconName") }
    foreach ($name in $names) {
        if (-not $allowed.Contains($name) -and $name -match ('^' + [regex]::Escape($modName) + '/[A-Za-z0-9._-]+$')) {
            Add-Failure "unexpected entry in package: $name"
        }
    }

    # --- DLL -----------------------------------------------------------------
    if ($hashes.ContainsKey("$modName/$dllName")) {
        $dllBytes = Read-ZipBytes ($archive.GetEntry("$modName/$dllName"))
        Check ($dllBytes.Length -gt 0) "packaged $dllName is empty"
        if ($dllBytes.Length -gt 0) {
            $peError = Get-PeX64Error $dllBytes
            if ($null -ne $peError) { Add-Failure "packaged $dllName`: $peError" }
        }
    }

    # --- Docs ----------------------------------------------------------------
    foreach ($doc in @("README.md", "README.ja.md")) {
        $entryName = "$modName/$doc"
        if (-not $hashes.ContainsKey($entryName)) { continue }
        $text = Read-ZipText ($archive.GetEntry($entryName))
        Check (-not [string]::IsNullOrWhiteSpace($text)) "$doc is empty"
        Check ($text.Contains($modName)) "$doc does not mention $modName"
    }

    # --- Cross-check against the current checkout (optional) -----------------
    if (-not $NoSourceCrossCheck) {
        $rootManifest = Join-Path $root "manifest.json"
        if (Test-Path -LiteralPath $rootManifest -PathType Leaf) {
            Compare-SourceHash "packaged manifest.json" "$modName/manifest.json" $rootManifest $hashes
            try {
                $rootVersion = [string](Get-JsonField (Get-Content -LiteralPath $rootManifest -Raw -Encoding UTF8 | ConvertFrom-Json) "version")
                if ($null -ne $version) {
                    Check ($rootVersion -eq $version) "manifest.json version ($version) does not match root manifest.json ($rootVersion)"
                }
            } catch {
                Add-Failure "root manifest.json is not valid JSON: $($_.Exception.Message)"
            }
        }
        $rootLip = Join-Path $root "lip.toml"
        if (Test-Path -LiteralPath $rootLip -PathType Leaf) {
            $lipText = Get-Content -LiteralPath $rootLip -Raw -Encoding UTF8
            $lipVersion = [regex]::Match($lipText, '(?m)^\s*version\s*=\s*"([^"]+)"\s*$')
            if (-not $lipVersion.Success) {
                Add-Failure "root lip.toml has no version"
            } elseif ($null -ne $version) {
                Check ($lipVersion.Groups[1].Value -eq $version) "manifest.json version ($version) does not match lip.toml ($($lipVersion.Groups[1].Value))"
            }
        }
        $rootXmake = Join-Path $root "xmake.lua"
        if (Test-Path -LiteralPath $rootXmake -PathType Leaf) {
            $xmakeText = Get-Content -LiteralPath $rootXmake -Raw -Encoding UTF8
            $xmakeVersion = [regex]::Match($xmakeText, 'modVersion\s*=\s*"([^"]+)"')
            if ($xmakeVersion.Success -and $null -ne $version) {
                Check ($xmakeVersion.Groups[1].Value -eq $version) "manifest.json version ($version) does not match xmake.lua modVersion ($($xmakeVersion.Groups[1].Value))"
            }
        }
        Compare-SourceHash "packaged modmenu.json" "$modName/modmenu.json" (Join-Path $root "modmenu.json") $hashes
        Compare-SourceHash "packaged README.md" "$modName/README.md" (Join-Path $root "README.md") $hashes
        Compare-SourceHash "packaged README.ja.md" "$modName/README.ja.md" (Join-Path $root "README.ja.md") $hashes
        Compare-SourceHash "packaged $dllName" "$modName/$dllName" (Join-Path $root "bin\$modName\$dllName") $hashes
        if ($null -ne $iconName) {
            Compare-SourceHash "packaged $iconName" "$modName/$iconName" (Join-Path $root "assets\$iconName") $hashes
        }
        foreach ($optional in @("LICENSE", "CHANGELOG.md")) {
            Compare-SourceHash "packaged $optional" "$modName/$optional" (Join-Path $root $optional) $hashes
        }
    }
} catch {
    Add-Failure "verification aborted: $($_.Exception.Message)"
} finally {
    if ($null -ne $archive) { $archive.Dispose() }
}

if ($failures.Count -gt 0) {
    foreach ($failure in $failures) { Write-Host "FAIL: $failure" }
    Write-Host ("FAILED: {0} check(s) failed for {1}" -f $failures.Count, $fullZip)
    exit 1
}

$zipSize = (Get-Item -LiteralPath $fullZip).Length
$zipHash = Get-Sha256File $fullZip
Write-Host "PASS: package verification succeeded"
Write-Host "Zip: $fullZip"
Write-Host "Size: $zipSize bytes"
Write-Host "SHA256: $zipHash"
Write-Host "Version: $version"
Write-Host "Entries: $($names.Count)"
exit 0
