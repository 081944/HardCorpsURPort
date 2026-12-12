param([string]$Cli = "$PSScriptRoot/../third_party/rexglue-0.10-cli/bin/rexglue.exe")
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$xex = Join-Path $repo 'roms/extracted/default.xex'
if ((Get-FileHash -LiteralPath $xex -Algorithm SHA256).Hash -ne '530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC') {
    throw 'Unexpected default.xex version; address-based hooks would be unsafe.'
}
Push-Location $repo
try {
    & $Cli codegen hcu_android_manifest.toml
    if ($LASTEXITCODE -ne 0) { throw "Codegen failed: $LASTEXITCODE" }
} finally { Pop-Location }
