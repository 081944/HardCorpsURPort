param(
    [string]$Sdk = "$env:LOCALAPPDATA/Android/Sdk",
    [string]$BuildDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/native'),
    [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$cmake = Join-Path $Sdk 'cmake/3.31.6/bin/cmake.exe'
$ninja = Join-Path $Sdk 'cmake/3.31.6/bin/ninja.exe'
$toolchain = Join-Path $Sdk 'ndk/29.0.14206865/build/cmake/android.toolchain.cmake'
& $cmake -S "$repo/android/app/src/main/cpp" -B $BuildDir -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_TOOLCHAIN_FILE=$toolchain" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_shared -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw 'Native CMake configure failed' }
& $cmake --build $BuildDir --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw 'Native compilation failed' }
