<#
.SYNOPSIS
  阶段 0：解压 ROM 7z、解包 STFS（本体 + DLC）、校验 default.xex。
.EXAMPLE
  pwsh -File tools/prepare_game_data.ps1 -RomDir "E:\roms\Hard Corps" -DataDir "E:\HardCorpsURPort_data"
  之后在仓库根目录建立 roms -> DataDir 的目录联接（若尚未建立）。
#>
param(
  [string]$RomDir = "E:\roms\Hard Corps",
  [string]$DataDir = "E:\HardCorpsURPort_data",
  [string]$SevenZip = "C:\Program Files\7-Zip\7z.exe"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$extractor = Join-Path $PSScriptRoot "stfs_extract.py"
$expectedXex = "530EDE8ED5271051A2AB19C077A97FB167E4F30B094C292E8F59D37D0D2069DC"

$pkgDir = Join-Path $DataDir "packages"
New-Item -ItemType Directory -Force $pkgDir | Out-Null

# 1. 7z（跳过 00009000 Avatar 物品包）
Get-ChildItem (Join-Path $RomDir "*.7z") | Where-Object { $_.Name -notmatch '\(58410A18\) \(Addon\)' } | ForEach-Object {
  Write-Host "7z x $($_.Name)"
  & $SevenZip x $_.FullName "-o$pkgDir" -y -bso0 -bsp0
  if ($LASTEXITCODE) { throw "7z failed: $($_.Name)" }
}

# 2. STFS 解包
$game = Get-ChildItem $pkgDir -Recurse -File | Where-Object { $_.Directory.Name -eq "000D0000" } | Select-Object -First 1
if (-not $game) { throw "未找到 000D0000 本体包" }
python $extractor extract $game.FullName (Join-Path $DataDir "extracted")
if ($LASTEXITCODE) { throw "STFS 解包失败" }

Get-ChildItem $pkgDir -Recurse -File | Where-Object { $_.Directory.Name -eq "00000002" } | ForEach-Object {
  $name = ($_.Directory.Parent.Parent.Name -replace '^Hard Corps - Uprising - ', '' -replace ' \(World\).*$', '') -replace ' ', ''
  python $extractor extract $_.FullName (Join-Path $DataDir "dlc_extracted\$name")
  if ($LASTEXITCODE) { throw "DLC 解包失败: $name" }
}

# 3. 校验
$hash = (Get-FileHash (Join-Path $DataDir "extracted\default.xex") -Algorithm SHA256).Hash
if ($hash -ne $expectedXex) { throw "default.xex SHA-256 不匹配: $hash（上游要求 $expectedXex）" }
Write-Host "default.xex SHA-256 OK ($hash)" -ForegroundColor Green

# 4. roms 联接
$link = Join-Path $repo "roms"
if (-not (Test-Path $link)) { New-Item -ItemType Junction -Path $link -Target $DataDir | Out-Null; Write-Host "roms -> $DataDir" }
