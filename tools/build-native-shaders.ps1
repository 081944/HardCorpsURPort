param(
    [switch]$AllContainers,
    [switch]$ScanGame,
    [switch]$MissingOnly,
    [ValidateRange(1,32)][int]$Jobs = 4,
    [string]$Validator = "$env:LOCALAPPDATA/Android/Sdk/ndk/29.0.14206865/shader-tools/windows-x86_64/spirv-val.exe",
    [string[]]$Reports = @(),
    [string]$Translator = 'D:/Port/MagnaCartaIIPort/out/renut/host/XenosRecomp.exe',
    [string]$Common = 'D:/Port/MagnaCartaIIPort/third_party/renut-deps/app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h',
    [string]$Dxc = 'D:/Port/AliceMadnessReturnsPort/out/renut/dxc/bin/x64/dxc.exe'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$work = Join-Path $repo 'build/native/shaders'
New-Item -ItemType Directory -Path "$work/hlsl","$work/spirv" -Force | Out-Null
if ($ScanGame) {
    & python "$PSScriptRoot/native_renderer/scan_shaders.py"
    if ($LASTEXITCODE) { throw 'Shader inventory failed' }
    $AllContainers = $true
}
$names = @()
if ($AllContainers -or !$Reports.Count) {
    $names = @(Get-ChildItem "$work/containers" -Filter '*.bin' -File | ForEach-Object BaseName)
    if (!$names.Count) { throw 'No captured shader containers in build/native/shaders/containers' }
    foreach ($movie in '9D7D9F03C1801F8D_vs','247180442A9D01BC_ps') {
        if ($movie -notin $names) { Write-Warning "Missing Opening.wmv shader $movie; run with -ScanGame." }
    }
}
foreach ($report in $Reports) {
    $data = Get-Content $report -Encoding UTF8 -Raw | ConvertFrom-Json
    foreach ($pair in $data.shader_pairs.PSObject.Properties.Name) {
        $parts = $pair.Split('/')
        $names += "$($parts[0])_vs"
        $names += "$($parts[1])_ps"
    }
}
$names = @($names | Sort-Object -Unique)
$results = $names | ForEach-Object -ThrottleLimit $Jobs -Parallel {
    $ErrorActionPreference = 'Stop'
    $PSNativeCommandUseErrorActionPreference = $false  # Record each tool's exit code below.
    $name = $_
    if ($name -cnotmatch '^[0-9A-F]{16}_(vs|ps)$') { throw "Invalid shader name: $name" }
    $work = $using:work
    $Common = $using:Common
    $Translator = $using:Translator
    $Dxc = $using:Dxc
    $Validator = $using:Validator
    $log = "$work/hlsl/$name.log"
    $spv = "$work/spirv/$name.spv"
    if ($using:MissingOnly -and (Test-Path -LiteralPath $spv)) {
        & $Validator --target-env vulkan1.1 $spv
        if ($LASTEXITCODE -eq 0) {
            $hash = (Get-FileHash -LiteralPath $spv -Algorithm SHA256).Hash
            return [pscustomobject]@{ name=$name; success=$true; sha256=$hash; log=$log }
        }
    }
    $arguments = @("$work/containers/$name.bin", "$work/hlsl/$name.hlsl", $Common)
    $start = [System.Diagnostics.ProcessStartInfo]::new($Translator)
    # HCU uploads the guest shadow, not Renut's separate shader literal bank.
    # In particular the WMV conversion coefficients in PS c253..255 must be inline.
    $start.Environment['BANJO_RENUT_LITERALS_CBUF'] = '0'
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($argument in $arguments) { $start.ArgumentList.Add($argument) }
    $process = [System.Diagnostics.Process]::Start($start)
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $finished = $process.WaitForExit(15000)
    if (-not $finished) { $process.Kill(); $process.WaitForExit() }
    Set-Content "$log.stdout" -Value $stdout.GetAwaiter().GetResult() -Encoding UTF8
    Set-Content "$log.stderr" -Value $stderr.GetAwaiter().GetResult() -Encoding UTF8
    $ok = $finished -and $process.ExitCode -eq 0
    $process.Dispose()
    if ($ok) {
        $path = "$work/hlsl/$name.hlsl"
        $source = Get-Content -LiteralPath $path -Raw -Encoding UTF8
        # Renut declares r0..r31, but HCU's longer post-process variants
        # also use higher temporaries. Match the existing zero initialization.
        $extra = [regex]::Matches($source, '\br(?:3[2-9]|[4-9]\d|\d{3})\b').Value | Sort-Object -Unique
        if ($extra) {
            $anchor = 'float4 r31 = 0.0;'
            if (!$source.Contains($anchor)) { throw "Unexpected register declarations: $name" }
            $decl = foreach ($reg in $extra) {
                if ($source -notmatch ('\bfloat4\s+' + $reg + '\b')) { "float4 $reg = 0.0;" }
            }
            $source = $source.Replace($anchor, (@($anchor) + $decl -join "`n`t"))
        }
        $stage = if ($name.EndsWith('_vs')) { 'vs_6_0' } else { 'ps_6_0' }
        $arguments = @('-DRENUT_RECOMP','-T',$stage,'-HV','2021','-all-resources-bound','-spirv','-fspv-target-env=vulkan1.1','-fvk-use-dx-layout','-Qstrip_debug','-E','main','-Fo',"$work/spirv/$name.tmp","$work/hlsl/$name.hlsl")
        if ($stage -eq 'vs_6_0') {
            $arguments += '-fvk-invert-y'
            # Adreno 740 lacks R8G8B8A8_USCALED. Match the UINT vertex fetch
            # in hcu_layout.h, then convert numerically for the Xenos registers.
            if ($source.Contains('BLENDINDICES0')) {
                $inputDecl = 'in float4 iBlendIndices0 : BLENDINDICES0'
                if (!$source.Contains($inputDecl)) { throw "Unexpected blend index declaration: $name" }
                $source = $source.Replace($inputDecl, 'in uint4 hcuBoneIds : BLENDINDICES0')
                $source = $source -replace '\biBlendIndices0\b', 'float4(hcuBoneIds)'
            }
        }
        Set-Content -LiteralPath $path -Value $source -NoNewline -Encoding UTF8
        & $Dxc @arguments *> $log
        $ok = $LASTEXITCODE -eq 0
    }
    if ($ok) {
        & $Validator --target-env vulkan1.1 "$work/spirv/$name.tmp" *>> $log
        $ok = $LASTEXITCODE -eq 0
    }
    if ($ok) {
        Move-Item -LiteralPath "$work/spirv/$name.tmp" -Destination $spv -Force
    }
    $sha256 = if ($ok) { (Get-FileHash -LiteralPath $spv -Algorithm SHA256).Hash }
    [pscustomobject]@{ name=$name; success=$ok; sha256=$sha256; log=$log }
}
$results = @($results | Sort-Object name)
ConvertTo-Json -InputObject $results -Depth 4 | Set-Content "$work/build-results.json" -Encoding UTF8
if ($results.Count -ne $names.Count) { throw 'Incomplete shader compilation' }
$results | Where-Object { !$_.success } | Format-Table -AutoSize
Write-Host "Validated $($results.Where({ $_.success }).Count) / $($names.Count) native shaders"
if ($results.Where({ -not $_.success }).Count) { throw 'Some native shaders failed; see build-results.json' }
