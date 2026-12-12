param(
    [Parameter(Mandatory)][string]$Serial,
    [switch]$FillMissing
)
$ErrorActionPreference = 'Stop'
$work = Join-Path $PSScriptRoot '../build/native/shaders'
$cache = '/sdcard/Games/HardCorpsUprising/cache/native_renderer'
$remote = "$cache/spirv"
$inventory = Get-Content "$work/inventory.json" -Raw -Encoding UTF8 | ConvertFrom-Json -AsHashtable
$build = Get-Content "$work/build-results.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$expected = @{}
foreach ($item in $build) {
    if (!$item.success -or $item.name -cnotmatch '^[0-9A-F]{16}_(vs|ps)$' -or $item.sha256 -notmatch '^[0-9a-f]{64}$') {
        throw "Incomplete build for $($item.name)"
    }
    $expected[$item.name] = $item.sha256
}
foreach ($name in $inventory.shaders.Keys) {
    if (!$expected.ContainsKey($name)) { throw "Missing build result for $name. Run build-native-shaders.ps1 -ScanGame" }
}

function Invoke-ShaderAdb {
    & adb -s $Serial @args
    if ($LASTEXITCODE) { throw "adb failed with exit code $LASTEXITCODE" }
}
function Get-ShaderDifferences {
    $actual = @{}
    $rows = Invoke-ShaderAdb shell find $remote -maxdepth 1 -type f -name "'*.spv'" -exec sha256sum '{}' +
    foreach ($row in $rows) {
        if ($row -match '^([0-9a-f]{64})\s+.*/([0-9a-f]{16}_(?:vs|ps))\.spv$') {
            $actual[$Matches[2]] = $Matches[1]
        }
    }
    foreach ($name in $expected.Keys) {
        if (!$actual.ContainsKey($name)) { $name }
        elseif ($actual[$name] -ne $expected[$name]) { throw "Different shader already on device: $name.spv" }
    }
}

# The live backend also records newly registered containers. Flag anything
# outside the build before a missing draw needs to be spotted visually.
if ($FillMissing) { Invoke-ShaderAdb shell mkdir -p $remote }
$dirs = Invoke-ShaderAdb shell ls $cache
if ($dirs -contains 'containers') {
    foreach ($file in (Invoke-ShaderAdb shell ls "$cache/containers")) {
        if ($file -match '^([0-9a-f]{16}_(?:vs|ps))\.bin$' -and !$expected.ContainsKey($Matches[1])) {
            Write-Warning "Runtime shader missing from build: $file"
        }
    }
}
$missing = @(Get-ShaderDifferences)
Write-Host "$($missing.Count) of $($expected.Count) shaders missing on $Serial"
if ($missing.Count -and !$FillMissing) { $missing | Sort-Object; return }
$paths = foreach ($name in $missing) {
    $path = "$work/spirv/$name.spv"
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expected[$name]) {
        throw "Shader changed since validation: $name"
    }
    $path
}
# Push files, never the directory. Keep each command below Windows' command line limit.
for ($i = 0; $i -lt $missing.Count; $i += 64) {
    $batch = @(@($paths)[$i..([Math]::Min($i + 64, $missing.Count) - 1)])
    Invoke-ShaderAdb push @batch "$remote/" | Out-Null
}
if ($missing.Count -and @(Get-ShaderDifferences).Count) { throw 'Device shader cache is incomplete' }
Write-Host "Verified $($expected.Count) shader hashes on $Serial"
