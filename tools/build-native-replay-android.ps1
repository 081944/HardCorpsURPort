param(
    [string]$Ndk = "$env:LOCALAPPDATA/Android/Sdk/ndk/29.0.14206865",
    [string]$RaymanSource = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/rayman-renderer-reference')
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$out = Join-Path $repo 'build/native/android'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$compiler = "$Ndk/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
$volk = "$RaymanSource/tools/native_renderer/thirdparty/volk"
& $compiler --target=aarch64-linux-android28 -std=c++23 -O2 -static-libstdc++ `
    "-I$repo/third_party/rexglue-android-arm64/include" "-I$volk" `
    "$repo/tools/native_renderer/hcu_replay.cpp" -x c++ "$volk/volk.c" -ldl -o "$out/hcu_replay"
if ($LASTEXITCODE -ne 0) { throw 'Android native replay build failed' }
