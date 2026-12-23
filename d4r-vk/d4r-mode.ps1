#requires -Version 5.1
<#
.SYNOPSIS
  Switch OptiScaler.ini between DX12, Vulkan upscaler-only, and Vulkan native DLSS-G profiles.

.DESCRIPTION
  Only the listed profile keys are modified. Every other line, comment, line ending,
  UTF-8 BOM state, and trailing newline is preserved. Spacing around '=' and trailing inline
  comments remain intact.

.PARAMETER Mode
  dx12 | vk-upscaler | vk-dlssg

.PARAMETER IniPath
  Optional alternate OptiScaler.ini (default: OptiScaler.ini next to this script).
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('dx12', 'vk-upscaler', 'vk-dlssg')]
    [string]$Mode,
    [string]$IniPath = ''
)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($IniPath)) { $IniPath = Join-Path $PSScriptRoot 'OptiScaler.ini' }

function Get-FullIniPath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'empty OptiScaler.ini path' }
    if ([System.IO.Path]::IsPathRooted($Path)) { return [System.IO.Path]::GetFullPath($Path) }
    return [System.IO.Path]::GetFullPath((Join-Path (Get-Location).ProviderPath $Path))
}

$commonVulkan = @(
    @{ Section = 'Upscalers'; Key = 'VulkanUpscaler';           Value = 'ffx' },
    @{ Section = 'FrameGen';  Key = 'FGOutput';                 Value = 'DLSSG' },
    @{ Section = 'FrameGen';  Key = 'FGNvngxReplacement';       Value = 'd4r' },
    @{ Section = 'Spoofing';  Key = 'Vulkan';                   Value = 'true' },
    @{ Section = 'Spoofing';  Key = 'VulkanExtensionSpoofing';  Value = 'false' },
    @{ Section = 'Spoofing';  Key = 'StreamlineSpoofing';       Value = 'true' },
    @{ Section = 'Plugins';   Key = 'LoadAsiPlugins';           Value = 'true' },
    @{ Section = 'fakenvapi'; Key = 'UseFakenvapi';             Value = 'true' }
)
$profiles = @{
    'dx12' = @(
        @{ Section = 'Upscalers'; Key = 'VulkanUpscaler';           Value = 'auto' },
        @{ Section = 'FrameGen';  Key = 'FGInput';                  Value = 'DLSSG' },
        @{ Section = 'FrameGen';  Key = 'FGOutput';                 Value = 'FlipMeter' },
        @{ Section = 'FrameGen';  Key = 'FGNvngxReplacement';       Value = 'd4r' },
        @{ Section = 'Spoofing';  Key = 'Vulkan';                   Value = 'auto' },
        @{ Section = 'Spoofing';  Key = 'VulkanExtensionSpoofing';  Value = 'auto' },
        @{ Section = 'Spoofing';  Key = 'StreamlineSpoofing';       Value = 'true' },
        @{ Section = 'Plugins';   Key = 'LoadAsiPlugins';           Value = 'true' },
        @{ Section = 'fakenvapi'; Key = 'UseFakenvapi';             Value = 'true' }
    )
    # Upscaler-only Vulkan games: OptiScaler upscales, d4r supplies FG.
    'vk-upscaler' = (@(
        @{ Section = 'FrameGen'; Key = 'FGInput'; Value = 'Upscaler' }
    ) + $commonVulkan)
    # Games that already expose native Vulkan DLSS-G: route FG through d4r.
    'vk-dlssg' = (@(
        @{ Section = 'FrameGen'; Key = 'FGInput'; Value = 'DLSSG' }
    ) + $commonVulkan)
}

$target = Get-FullIniPath $IniPath
if (-not (Test-Path -LiteralPath $target -PathType Leaf)) { throw "OptiScaler.ini not found: $target" }
$bytes = [System.IO.File]::ReadAllBytes($target)
$offset = 0
$hasBom = $false
if ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) {
    $offset = 3
    $hasBom = $true
}
$utf8 = New-Object System.Text.UTF8Encoding($false, $true)
try {
    $text = $utf8.GetString($bytes, $offset, $bytes.Length - $offset)
} catch {
    throw "OptiScaler.ini is not valid UTF-8: $target"
}
if ($text.IndexOf([char]0) -ge 0) { throw "OptiScaler.ini contains NUL characters: $target" }

$lines = New-Object System.Collections.Generic.List[object]
$pos = 0
while ($pos -lt $text.Length) {
    $nl = $text.IndexOf("`n", $pos)
    if ($nl -lt 0) {
        $content = $text.Substring($pos)
        $eol = ''
        $pos = $text.Length
    } else {
        if ($nl -gt $pos -and $text[$nl - 1] -eq "`r") {
            $content = $text.Substring($pos, $nl - $pos - 1)
            $eol = "`r`n"
        } else {
            $content = $text.Substring($pos, $nl - $pos)
            $eol = "`n"
        }
        $pos = $nl + 1
    }
    $lines.Add([pscustomobject]@{
        Text = $content; Eol = $eol; Section = ''; IsKey = $false; Key = ''
        ValueStart = -1; ValueEnd = -1
    })
}

$section = ''
foreach ($line in $lines) {
    $trim = $line.Text.Trim()
    if ($trim.Length -ge 2 -and $trim[0] -eq '[' -and $trim[$trim.Length - 1] -eq ']') {
        $section = $trim.Substring(1, $trim.Length - 2).Trim()
        $line.Section = $section
        continue
    }
    $line.Section = $section
    if ($trim.Length -eq 0 -or $trim[0] -eq ';' -or $trim[0] -eq '#') { continue }
    $eq = $line.Text.IndexOf('=')
    if ($eq -lt 0) { continue }
    $rhs = $eq + 1
    $semi = $line.Text.IndexOf(';', $rhs)
    $valueEndAll = if ($semi -ge 0) { $semi } else { $line.Text.Length }
    $vs = $rhs
    while ($vs -lt $valueEndAll -and [char]::IsWhiteSpace($line.Text[$vs])) { $vs++ }
    $ve = $valueEndAll
    while ($ve -gt $vs -and [char]::IsWhiteSpace($line.Text[$ve - 1])) { $ve-- }
    $line.IsKey = $true
    $line.Key = $line.Text.Substring(0, $eq).Trim()
    $line.ValueStart = $vs
    $line.ValueEnd = $ve
}

$changes = New-Object System.Collections.Generic.List[string]
$keyMode = $Mode.ToLowerInvariant()
foreach ($setting in $profiles[$keyMode]) {
    $matches = @($lines | Where-Object {
        $_.Section -ieq $setting.Section -and $_.IsKey -and $_.Key -ieq $setting.Key
    })
    if ($matches.Count -eq 0) { throw "OptiScaler.ini: missing [$($setting.Section)] $($setting.Key)" }
    if ($matches.Count -gt 1) { throw "OptiScaler.ini: duplicate [$($setting.Section)] $($setting.Key)" }
    $line = $matches[0]
    $current = $line.Text.Substring($line.ValueStart, $line.ValueEnd - $line.ValueStart)
    if ($current -cne $setting.Value) {
        $changes.Add(("[{0}] {1}: {2} -> {3}" -f $setting.Section, $setting.Key, $current, $setting.Value))
        $line.Text = $line.Text.Substring(0, $line.ValueStart) + $setting.Value + $line.Text.Substring($line.ValueEnd)
    }
}

if ($changes.Count -eq 0) {
    Write-Host ("d4r-mode: {0} already matches ({1})" -f $keyMode, $target)
    exit 0
}

$sb = New-Object System.Text.StringBuilder
foreach ($line in $lines) {
    [void]$sb.Append($line.Text)
    [void]$sb.Append($line.Eol)
}
$newText = $sb.ToString()
$newBytes = $utf8.GetBytes($newText)
if ($hasBom) {
    $ms = New-Object System.IO.MemoryStream
    $bomBytes = [byte[]](0xEF, 0xBB, 0xBF)
    $ms.Write($bomBytes, 0, $bomBytes.Length)
    $ms.Write($newBytes, 0, $newBytes.Length)
    $newBytes = $ms.ToArray()
    $ms.Dispose()
}

$tmp = $target + '.d4r-mode.tmp'
[System.IO.File]::WriteAllBytes($tmp, $newBytes)
try {
    [System.IO.File]::Replace($tmp, $target, [NullString]::Value)
} catch {
    [System.IO.File]::Copy($tmp, $target, $true)
    [System.IO.File]::Delete($tmp)
}

Write-Host ("d4r-mode: {0} applied to {1} ({2} change(s))" -f $keyMode, $target, $changes.Count)
foreach ($c in $changes) { Write-Host ("  " + $c) }
exit 0
