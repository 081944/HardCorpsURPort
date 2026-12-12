param(
    [string]$Serial,
    [string]$DataDir = "$PSScriptRoot/../roms"
)
$ErrorActionPreference = 'Stop'
$root = '/sdcard/Games/HardCorpsUprising'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Serial) {
    $devices = @(& adb devices | Select-String '^\S+\s+device$' | ForEach-Object { ($_.Line -split '\s+')[0] })
    if ($devices.Count -ne 1) { throw 'Connect exactly one authorized device or supply -Serial.' }
    $Serial = $devices[0]
}
function Invoke-Adb {
    & adb -s $Serial @args
    if ($LASTEXITCODE -ne 0) { throw "adb failed ($LASTEXITCODE): $args" }
}
$source = Join-Path $DataDir 'extracted'
$xex = Join-Path $source 'default.xex'
$expected = '530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC'
if ((Get-FileHash -LiteralPath $xex -Algorithm SHA256).Hash -ne $expected) { throw 'Unsupported default.xex.' }
$dlc = @(Get-ChildItem -LiteralPath (Join-Path $DataDir 'packages') -Recurse -File | Where-Object { $_.Directory.Name -eq '00000002' })
if ($dlc.Count -ne 3) { throw "Expected 3 DLC packages, found $($dlc.Count)." }
Invoke-Adb shell mkdir -p "$root/game" "$root/user_data" "$root/cache" "$root/logs" "$root/Content/0000000000000000/58410A18/00000002"
# Sync only game assets. Existing user_data, settings, cache and logs are never pushed over.
Invoke-Adb push --sync "$source/." "$root/game/"
foreach ($file in $dlc) {
    $destination = "$root/Content/0000000000000000/58410A18/00000002/$($file.Name)"
    Invoke-Adb push --sync $file.FullName $destination
    $remote = Invoke-Adb shell sha256sum $destination
    if (($remote -split '\s+')[0] -ne (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash) { throw "DLC checksum mismatch: $($file.Name)" }
}
$remote = Invoke-Adb shell sha256sum "$root/game/default.xex"
if (($remote -split '\s+')[0] -ne $expected) { throw 'Device default.xex checksum mismatch.' }
$localCount = @(Get-ChildItem -LiteralPath $source -Recurse -File).Count
$remoteFiles = @(Invoke-Adb shell find "$root/game" -type f)
if ($remoteFiles.Count -ne $localCount) { throw "Asset count mismatch: local=$localCount device=$($remoteFiles.Count)" }
$staging = Join-Path $repo 'build/deploy'
New-Item -ItemType Directory -Force $staging | Out-Null
Set-Content -LiteralPath "$staging/titleid.txt" -Value '58410A18' -Encoding UTF8
Invoke-Adb push "$staging/titleid.txt" "$root/titleid.txt"
& adb -s $Serial shell test -e "$root/hcu.toml"
if ($LASTEXITCODE -eq 1) { Invoke-Adb push "$repo/config/hcu.toml" "$root/hcu.toml" }
elseif ($LASTEXITCODE -ne 0) { throw 'Could not check existing device configuration.' }
$report = [ordered]@{
    date = (Get-Date).ToString('o')
    serial = $Serial
    root = $root
    xexSha256 = $expected
    gameFiles = $localCount
    dlcPackages = @($dlc | ForEach-Object { @{ name = $_.Name; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash } })
}
$report | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$staging/deployment.json" -Encoding UTF8
Invoke-Adb push "$staging/deployment.json" "$root/deployment.json"
Write-Host "Verified $localCount game files and 3 DLC packages at $root on $Serial."
