param(
    [Parameter(Mandatory = $true)][string]$PresetFile
)
$ErrorActionPreference = 'Stop'
$culture = [System.Globalization.CultureInfo]::InvariantCulture
$lines = [System.IO.File]::ReadAllLines($PresetFile)
$entryPattern = '^(?<prefix>\\s*\\{\\s*"[^"]+"\\s*,\\s*"[^"]+"\\s*,\\s*[-+]?\\d+(?:\\.\\d+)?f\\s*,\\s*\\{)(?<knobs>[^}]+)(?<suffix>\\}\\s*,\\s*\\{.*)$'
$tailPattern = '(?<prefix>\\}\\s*,\\s*[-+]?\\d+(?:\\.\\d+)?f\\s*,\\s*)(?<wet>[-+]?\\d+(?:\\.\\d+)?)f(?<suffix>\\s*\\},?\\s*)$'
$patched = 0
for ($i = 0; $i -lt $lines.Length; $i++) {
    $m = [regex]::Match($lines[$i], $entryPattern)
    if (-not $m.Success) { continue }
    $values = $m.Groups['knobs'].Value.Split(',')
    if ($values.Count -ne 15) { throw "Preset knob count mismatch at line $($i + 1): $($values.Count)" }
    $limits = @{ 8 = 22.0; 10 = 8.0; 11 = 50.0; 13 = 45.0 }
    for ($k = 0; $k -lt 15; $k++) {
        $numberText = ($values[$k] -replace 'f','').Trim()
        $number = [double]::Parse($numberText, $culture)
        if ($limits.ContainsKey($k) -and $number -gt $limits[$k]) { $number = $limits[$k] }
        $values[$k] = ' ' + $number.ToString('0.0', $culture) + 'f'
    }
    $line = $m.Groups['prefix'].Value + ($values -join ',') + $m.Groups['suffix'].Value
    $tail = [regex]::Match($line, $tailPattern)
    if (-not $tail.Success) { throw "Preset wet/dry field not found at line $($i + 1)" }
    $wet = [double]::Parse($tail.Groups['wet'].Value, $culture)
    if ($wet -gt 55.0) { $wet = 55.0 }
    $line = $tail.Groups['prefix'].Value + $wet.ToString('0.0', $culture) + 'f' + $tail.Groups['suffix'].Value
    $lines[$i] = $line
    $patched++
}
if ($patched -ne 36) { throw "Expected 36 factory presets, patched $patched; refusing incomplete preset update." }
[System.IO.File]::WriteAllLines($PresetFile, $lines, [System.Text.UTF8Encoding]::new($false))
Write-Host "Validated and bounded FX on all $patched factory presets (delay <=22%, reverb <=8%, size <=50%, intensity <=45%, wet/dry <=55%)."
