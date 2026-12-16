param(
    [string]$XenosSource = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/xenosrecomp-native-source'),
    [string]$RaymanSource = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/rayman-renderer-reference'),
    [string]$FmtInclude = 'D:/Port/MagnaCartaIIPort/third_party/renut-deps/app/thirdparty/reblue-XenosRecomp/thirdparty/fmt/include',
    [string]$Compiler = 'C:/w64devkit/w64devkit/bin/g++.exe'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$out = Join-Path $repo 'build/native'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$translator = "$XenosSource/XenosRecomp"
$source = Get-Content "$translator/shader_recompiler.cpp" -Encoding UTF8 -Raw
# GCC rejects the upstream MSVC local anonymous structs. Use named union words
# and references with identical storage, without changing instruction translation.
$pattern = '(?s)union\s*\{\s*ControlFlowInstruction controlFlow\[2\];\s*struct\s*\{\s*uint32_t code0;\s*uint32_t code1;\s*uint32_t code2;\s*uint32_t code3;\s*\};\s*\};'
if ([regex]::Matches($source, $pattern).Count -ne 1) { throw 'Unexpected control-flow union; inspect translator revision' }
$source = [regex]::Replace($source, $pattern, @'
union { ControlFlowInstruction controlFlow[2]; uint32_t words[4]; } cf;
auto& controlFlow=cf.controlFlow;
auto& code0=cf.words[0]; auto& code1=cf.words[1]; auto& code2=cf.words[2]; auto& code3=cf.words[3];
'@)
$pattern = '(?s)union\s*\{\s*VertexFetchInstruction vertexFetch;\s*TextureFetchInstruction textureFetch;\s*AluInstruction alu;\s*struct\s*\{\s*uint32_t code0;\s*uint32_t code1;\s*uint32_t code2;\s*\};\s*\};'
if ([regex]::Matches($source, $pattern).Count -ne 1) { throw 'Unexpected instruction union; inspect translator revision' }
$source = [regex]::Replace($source, $pattern, @'
union { VertexFetchInstruction vertexFetch; TextureFetchInstruction textureFetch; AluInstruction alu; uint32_t words[3]; } instruction;
auto& vertexFetch=instruction.vertexFetch; auto& textureFetch=instruction.textureFetch; auto& alu=instruction.alu;
auto& code0=instruction.words[0]; auto& code1=instruction.words[1]; auto& code2=instruction.words[2];
'@)
Set-Content "$out/shader_recompiler_portable.cpp" -Value $source -Encoding UTF8
$pattern = '(?s)union\s*\{\s*uint32_t value;\s*struct\s*\{\s*int8_t x;\s*int8_t y;\s*int8_t z;\s*int8_t w;\s*\};\s*\};'
# Older upstream also uses a local union for literal float4 constants.
$literal = Get-Content "$out/shader_recompiler_portable.cpp" -Encoding UTF8 -Raw
if ([regex]::IsMatch($literal, $pattern)) {
    $literal = [regex]::Replace($literal, $pattern, 'uint32_t value; auto* components=reinterpret_cast<int8_t*>(&value); auto& x=components[0]; auto& y=components[1]; auto& z=components[2]; auto& w=components[3];')
    Set-Content "$out/shader_recompiler_portable.cpp" -Value $literal -Encoding UTF8
}
& $Compiler -std=c++23 -O2 -DFMT_HEADER_ONLY -include "$repo/tools/native_renderer/translator_pch.h" "-I$translator" "-I$FmtInclude" "-I$repo/tools/native_renderer" "$repo/tools/native_renderer/shader_translate.cpp" "$out/shader_recompiler_portable.cpp" -o "$out/shader_translate.exe"
if ($LASTEXITCODE -ne 0) { throw 'Shader translator compilation failed' }
$volk = "$RaymanSource/tools/native_renderer/thirdparty/volk"
& $Compiler -std=c++23 -O2 "-I$repo/third_party/rexglue-android-arm64/include" "-I$volk" "$repo/tools/native_renderer/hcu_replay.cpp" "$volk/volk.c" -o "$out/hcu_replay.exe"
if ($LASTEXITCODE -ne 0) { throw 'Native Vulkan replay compilation failed' }
