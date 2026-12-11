param(
    [Parameter(Mandatory = $true)][string]$PresetFile
)
$ErrorActionPreference = 'Stop'
$culture = [System.Globalization.CultureInfo]::InvariantCulture
$lines = [System.IO.File]::ReadAllLines($PresetFile)

# Match a complete one-line aggregate entry. Keep every character outside the
# knob and wet/dry numeric fields; never rebuild a line from a partial regex group.
$entryPattern = '^(?<head>\s*\{\s*"[^"]+"\s*,\s*"[^"]+"\s*,\s*[-+]?\d+(?:\.\d+)?f\s*,\s*\{)(?<knobs>[^}]+)(?<middle>\}\s*,\s*\{.*\}\s*,\s*[-+]?\d+(?:\.\d+)?f\s*,\s*)(?<wet>[-+]?\d+(?:\.\d+)?)(?<tail>f\s*\}\s*,?\s*)$'
$patched = 0
$limits = @{ 8 = 22.0; 10 = 8.0; 11 = 50.0; 13 = 45.0 }

for ($i = 0; $i -lt $lines.Length; $i++) {
    $m = [regex]::Match($lines[$i], $entryPattern)
    if (-not $m.Success) { continue }

    $values = $m.Groups['knobs'].Value.Split(',')
    if ($values.Count -ne 15) {
        throw "Preset knob count mismatch at line $($i + 1): $($values.Count)"
    }

    for ($k = 0; $k -lt 15; $k++) {
        $numberText = ($values[$k] -replace 'f','').Trim()
        $number = [double]::Parse($numberText, $culture)
        if (-not [double]::IsFinite($number)) { throw "Non-finite knob at line $($i + 1), index $k" }
        if ($limits.ContainsKey($k) -and $number -gt $limits[$k]) { $number = $limits[$k] }
        $values[$k] = ' ' + $number.ToString('0.0', $culture) + 'f'
    }

    $wet = [double]::Parse($m.Groups['wet'].Value, $culture)
    if (-not [double]::IsFinite($wet)) { throw "Non-finite wet/dry value at line $($i + 1)" }
    if ($wet -gt 55.0) { $wet = 55.0 }

    $lines[$i] = $m.Groups['head'].Value + ($values -join ',') +
        $m.Groups['middle'].Value + $wet.ToString('0.0', $culture) +
        $m.Groups['tail'].Value
    $patched++
}

if ($patched -ne 36) {
    throw "Expected 36 factory presets, patched $patched; refusing incomplete preset update."
}

# Structural guard: every preset entry must remain a complete initializer.
$joined = [string]::Join("`n", $lines)
if (($joined.ToCharArray() | Where-Object { $_ -eq '{' }).Count -ne
    ($joined.ToCharArray() | Where-Object { $_ -eq '}' }).Count) {
    throw "Preset header brace balance failed after patch; source was not accepted."
}
if (($joined -split '"').Count -lt 70) {
    throw "Preset header sanity check failed after patch."
}

[System.IO.File]::WriteAllLines($PresetFile, $lines, [System.Text.UTF8Encoding]::new($false))
Write-Host "Validated and bounded FX on all $patched factory presets (delay <=22%, reverb <=8%, size <=50%, intensity <=45%, wet/dry <=55%)."
