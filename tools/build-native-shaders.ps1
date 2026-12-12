param(
    [switch]$AllContainers,
    [string[]]$Reports = @(),
    [string]$Translator = 'D:/Port/MagnaCartaIIPort/out/renut/host/XenosRecomp.exe',
    [string]$Common = 'D:/Port/MagnaCartaIIPort/third_party/renut-deps/app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h',
    [string]$Dxc = 'D:/Port/AliceMadnessReturnsPort/out/renut/dxc/bin/x64/dxc.exe'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$work = Join-Path $repo 'build/native/shaders'
New-Item -ItemType Directory -Path "$work/hlsl","$work/spirv" -Force | Out-Null
$names = @()
if ($AllContainers -or !$Reports.Count) {
    $names = @(Get-ChildItem "$work/containers" -Filter '*.bin' -File | ForEach-Object BaseName)
    if (!$names.Count) { throw 'No captured shader containers in build/native/shaders/containers' }
    foreach ($movie in '9D7D9F03C1801F8D_vs','247180442A9D01BC_ps') {
        if ($movie -notin $names) { Write-Warning "Missing Opening.wmv shader $movie; capture the title movie and import its containers." }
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
$results = @()
foreach ($name in ($names | Sort-Object -Unique)) {
    $log = "$work/hlsl/$name.log"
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
    if ($ok) {
        $stage = if ($name.EndsWith('_vs')) { 'vs_6_0' } else { 'ps_6_0' }
        $arguments = @('-DRENUT_RECOMP','-T',$stage,'-HV','2021','-all-resources-bound','-spirv','-fspv-target-env=vulkan1.1','-fvk-use-dx-layout','-Qstrip_debug','-E','main','-Fo',"$work/spirv/$name.spv","$work/hlsl/$name.hlsl")
        if ($stage -eq 'vs_6_0') {
            $arguments += '-fvk-invert-y'
            # Adreno 740 lacks R8G8B8A8_USCALED. Match the UINT vertex fetch
            # in hcu_layout.h, then convert numerically for the Xenos registers.
            $path = "$work/hlsl/$name.hlsl"
            $source = Get-Content -LiteralPath $path -Raw -Encoding UTF8
            if ($source.Contains('BLENDINDICES0')) {
                $inputDecl = 'in float4 iBlendIndices0 : BLENDINDICES0'
                if (!$source.Contains($inputDecl)) { throw "Unexpected blend index declaration: $name" }
                $source = $source.Replace($inputDecl, 'in uint4 hcuBoneIds : BLENDINDICES0')
                $source = $source -replace '\biBlendIndices0\b', 'float4(hcuBoneIds)'
                Set-Content -LiteralPath $path -Value $source -NoNewline -Encoding UTF8
            }
        }
        & $Dxc @arguments *> $log
        $ok = $LASTEXITCODE -eq 0
    }
    $results += [pscustomobject]@{ name=$name; success=$ok; log=$log }
}
$results | ConvertTo-Json -Depth 4 | Set-Content "$work/build-results.json" -Encoding UTF8
$results | Format-Table -AutoSize
if ($results.Where({ -not $_.success }).Count) { throw 'Some native shaders failed; see build-results.json' }
