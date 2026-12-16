# Run only after an explicit request to generate an APK.
param(
    [string]$NativeBuildDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build/native'),
    [string]$JavaHome = 'C:/Program Files/Android/Android Studio/jbr'
)
$ErrorActionPreference = 'Stop'
$objects = @(Get-ChildItem -LiteralPath "$NativeBuildDir/CMakeFiles/hcu_recomp.dir" -Recurse -Filter 'hcu_init.cpp.o' -File)
if ($objects.Count -ne 1) { throw 'Compile the native baseline first (tools/build-native.ps1).' }
$objectDir = $objects[0].Directory.FullName.Replace('\', '/')
& "$PSScriptRoot/gradle.ps1" -JavaHome $JavaHome -GradleArguments ':app:assembleDebug',"-PhcuRecompObjectDir=$objectDir",'--console=plain','--max-workers=4'
if ($LASTEXITCODE -ne 0) { throw 'APK build failed.' }
