param(
    [Parameter(Mandatory = $true)][string]$PresetFile
)
$ErrorActionPreference = 'Stop'
$culture = [System.Globalization.CultureInfo]::InvariantCulture
$lines = [System.IO.File]::ReadAllLines($PresetFile)

# Parse each complete C++ aggregate into its original fields. Reconstructing
# every named group prevents the previous partial-prefix bug from deleting
# the preset's EQ/compressor data.
$entryPattern = '^(?<head>\s*\{\s*"[^"]+"\s*,\s*"[^"]+"\s*,\s*[-+]?\d+(?:\.\d+)?f\s*,\s*\{)(?<knobs>[^}]+)(?<eqHead>\}\s*,\s*\{)(?<eq>[^}]+)(?<compHead>\}\s*,\s*\{)(?<comp>[^}]+)(?<tailHead>\}\s*,\s*[-+]?\d+(?:\.\d+)?f\s*,\s*)(?<wet>[-+]?\d+(?:\.\d+)?)(?<tail>f\s*\}\s*,?\s*)$'
$patched = 0
$limits = @{ 8 = 22.0; 10 = 8.0; 11 = 50.0; 13 = 45.0 }
$eqGainIndexes = @(1, 4, 7, 10, 13, 16)

for ($i = 0; $i -lt $lines.Length; $i++) {
    $m = [regex]::Match($lines[$i], $entryPattern)
    if (-not $m.Success) { continue }

    $values = $m.Groups['knobs'].Value.Split(',')
    $eqValues = $m.Groups['eq'].Value.Split(',')
    $compValues = $m.Groups['comp'].Value.Split(',')
    if ($values.Count -ne 15) { throw "Preset knob count mismatch at line $($i + 1): $($values.Count)" }
    if ($eqValues.Count -ne 18) { throw "Preset EQ count mismatch at line $($i + 1): $($eqValues.Count)" }
    if ($compValues.Count -ne 5) { throw "Preset compressor count mismatch at line $($i + 1): $($compValues.Count)" }

    for ($k = 0; $k -lt 15; $k++) {
        $number = [double]::Parse(($values[$k] -replace 'f','').Trim(), $culture)
        if (-not [double]::IsFinite($number)) { throw "Non-finite knob at line $($i + 1), index $k" }
        if ($limits.ContainsKey($k) -and $number -gt $limits[$k]) { $number = $limits[$k] }
        $values[$k] = ' ' + $number.ToString('0.0', $culture) + 'f'
    }

    for ($k = 0; $k -lt 18; $k++) {
        $number = [double]::Parse(($eqValues[$k] -replace 'f','').Trim(), $culture)
        if (-not [double]::IsFinite($number)) { throw "Non-finite EQ value at line $($i + 1), index $k" }
        if ($eqGainIndexes -contains $k) { $number = [Math]::Clamp($number, -5.0, 5.0) }
        $eqValues[$k] = ' ' + $number.ToString('0.0', $culture) + 'f'
    }

    for ($k = 0; $k -lt 5; $k++) {
        $number = [double]::Parse(($compValues[$k] -replace 'f','').Trim(), $culture)
        if (-not [double]::IsFinite($number)) { throw "Non-finite compressor value at line $($i + 1), index $k" }
        $compValues[$k] = ' ' + $number.ToString('0.0', $culture) + 'f'
    }

    $wet = [double]::Parse($m.Groups['wet'].Value, $culture)
    if (-not [double]::IsFinite($wet)) { throw "Non-finite wet/dry value at line $($i + 1)" }
    if ($wet -gt 55.0) { $wet = 55.0 }

    $lines[$i] = $m.Groups['head'].Value + ($values -join ',') +
        $m.Groups['eqHead'].Value + ($eqValues -join ',') +
        $m.Groups['compHead'].Value + ($compValues -join ',') +
        $m.Groups['tailHead'].Value + $wet.ToString('0.0', $culture) +
        $m.Groups['tail'].Value
    $patched++
}

if ($patched -ne 36) {
    throw "Expected 36 factory presets, patched $patched; refusing incomplete preset update."
}

$joined = [string]::Join("`n", $lines)
$openBraces = ($joined.ToCharArray() | Where-Object { $_ -eq '{' }).Count
$closeBraces = ($joined.ToCharArray() | Where-Object { $_ -eq '}' }).Count
if ($openBraces -ne $closeBraces) { throw "Preset header brace balance failed after patch." }
if (($joined -split '"').Count -lt 70) { throw "Preset header sanity check failed after patch." }

[System.IO.File]::WriteAllLines($PresetFile, $lines, [System.Text.UTF8Encoding]::new($false))
Write-Host "Validated all $patched presets: delay <=22%, reverb <=8%, size <=50%, intensity <=45%, wet/dry <=55%, EQ gains within +/-5 dB."
