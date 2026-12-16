param(
    [string]$Reference = 'D:/Port/AliceMadnessReturnsPort',
    [string]$BuildRoot = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build')
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
foreach ($name in @('rexglue-android-arm64', 'libadrenotools')) {
    $source = Join-Path $Reference "third_party/$name"
    if (-not (Test-Path -LiteralPath $source)) { throw "Missing reference dependency: $source" }
    $destination = Join-Path $repo "third_party/$name"
    if (-not (Test-Path -LiteralPath $destination)) {
        New-Item -ItemType Junction -Path $destination -Target $source | Out-Null
    }
}
New-Item -ItemType Directory -Force $BuildRoot | Out-Null
if (-not (Test-Path -LiteralPath "$repo/build")) {
    New-Item -ItemType Junction -Path "$repo/build" -Target $BuildRoot | Out-Null
}
$jni = Join-Path $repo 'android/app/src/main/jniLibs/arm64-v8a'
$driver = Join-Path $repo 'android/app/src/main/assets/turnip-26-r8'
New-Item -ItemType Directory -Force $jni, $driver | Out-Null
foreach ($name in @('librexruntimerd.so', 'librexgpu-xenosrd.so')) {
    $librarySource = "$repo/third_party/rexglue-android-arm64/lib/$name"
    if ($name -eq 'librexgpu-xenosrd.so' -and (Test-Path "$repo/build/xenos/$name")) {
        $librarySource = "$repo/build/xenos/$name"
    }
    Copy-Item -LiteralPath $librarySource -Destination "$jni/$name"
}
Copy-Item -Path "$Reference/android/app/src/main/assets/turnip-26-r8/*" -Destination $driver
$sdk = "$env:LOCALAPPDATA/Android/Sdk".Replace('\', '/')
Set-Content -LiteralPath "$repo/android/local.properties" -Value "sdk.dir=$sdk" -Encoding UTF8
$manifest = [ordered]@{
    source = $Reference
    note = 'Reference Android runtime. Uses the locally built patched Xenos plugin when available; see docs/android-progress.md.'
    libraries = @(Get-ChildItem -LiteralPath $jni -Filter '*.so' | ForEach-Object {
        @{ name = $_.Name; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })
}
$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$repo/build/android-sdk-baseline.json" -Encoding UTF8
