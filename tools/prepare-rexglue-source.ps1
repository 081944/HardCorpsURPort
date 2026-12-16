param([string]$SourceDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/rexglue-sdk-src'))
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$baseline = 'f5337cdc947ff6d4c4196737e2c807a48f2a1fc2'
function Invoke-Git {
    & git @args
    if ($LASTEXITCODE -ne 0) { throw "git failed ($LASTEXITCODE): $args" }
}
function Get-TextHash([string]$Text) {
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($Text)))
}
if (-not (Test-Path -LiteralPath $SourceDir)) {
    Invoke-Git clone --depth 1 --branch v0.10.0 https://github.com/rexglue/rexglue-sdk.git $SourceDir
}
$revision = (Invoke-Git -C $SourceDir rev-parse HEAD).Trim()
if ($revision -ne $baseline) { throw "Unexpected SDK baseline: $revision" }
$patches = @(Get-ChildItem -LiteralPath "$repo/patches/rexglue-sdk" -Filter '*.patch' -File |
    Where-Object { $_.Name -notlike '*.windows.patch' } | Sort-Object Name)
if (-not $patches.Count) { throw 'No Android/POSIX patches found.' }
$inputs = @($patches | ForEach-Object { "$($_.Name) $((Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash)" })
$fingerprint = Get-TextHash ($inputs -join "`n")
$stamp = Join-Path $SourceDir '.hcu-android-patches.json'
if (Test-Path -LiteralPath $stamp) {
    $previous = Get-Content -LiteralPath $stamp -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($previous.baseline -ne $baseline -or $previous.patchSet -ne $fingerprint) {
        throw 'Source stamp differs. Use a new source directory to preserve the current checkout.'
    }
    $diff = (Invoke-Git -C $SourceDir diff --binary HEAD) -join "`n"
    if ((Get-TextHash $diff) -ne $previous.diffHash) { throw 'Patched source has additional edits; inspect it before rebuilding.' }
    Write-Host "Verified existing patched SDK ($($patches.Count) patches)."
    return
}
$status = Invoke-Git -C $SourceDir status --porcelain
if ($status) { throw 'SDK source has local changes; use a clean source directory.' }
foreach ($patch in $patches) {
    Write-Host "Applying $($patch.Name)"
    Invoke-Git -C $SourceDir apply --check $patch.FullName
    Invoke-Git -C $SourceDir apply $patch.FullName
}
$diff = (Invoke-Git -C $SourceDir diff --binary HEAD) -join "`n"
[ordered]@{
    baseline = $baseline
    platform = 'android-arm64 (common + POSIX/Vulkan patches)'
    patchSet = $fingerprint
    diffHash = Get-TextHash $diff
    patches = $inputs
    status = 'Source prepared only; Android platform implementation and runtime build still required.'
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $stamp -Encoding UTF8
Write-Host "Prepared $($patches.Count) patches. This does not build or replace the Android SDK."
