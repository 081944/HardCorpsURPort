param(
    [string]$Sdk = "$env:LOCALAPPDATA/Android/Sdk",
    [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$source = Join-Path $repo 'third_party/rexglue-sdk-src'
if (-not (Test-Path "$source/.hcu-android-patches.json")) {
    throw 'Run tools/prepare-rexglue-source.ps1 first.'
}
& git -C $source submodule update --init --depth 1 thirdparty/glslang
if ($LASTEXITCODE -ne 0) { throw 'Pinned glslang checkout failed.' }
$overlay = Join-Path $repo 'build/gpu-include/rex'
New-Item -ItemType Directory -Path $overlay -Force | Out-Null
if (-not (Test-Path "$overlay/graphics")) {
    New-Item -ItemType Junction -Path "$overlay/graphics" -Target "$source/include/rex/graphics" | Out-Null
}
$cmake = Join-Path $Sdk 'cmake/3.31.6/bin/cmake.exe'
$ninja = Join-Path $Sdk 'cmake/3.31.6/bin/ninja.exe'
$toolchain = Join-Path $Sdk 'ndk/29.0.14206865/build/cmake/android.toolchain.cmake'
& $cmake -S "$repo/tools/xenos" -B "$repo/build/xenos" -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_TOOLCHAIN_FILE=$toolchain" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_shared -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw 'Xenos configure failed.' }
& $cmake --build "$repo/build/xenos" --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw 'Xenos build failed.' }
$library = "$repo/build/xenos/librexgpu-xenosrd.so"
Copy-Item -LiteralPath $library -Destination "$repo/android/app/src/main/jniLibs/arm64-v8a/librexgpu-xenosrd.so" -Force
Get-FileHash -LiteralPath $library -Algorithm SHA256
