param(
    [string]$JavaHome = 'C:/Program Files/Android/Android Studio/jbr',
    [Parameter(ValueFromRemainingArguments)] [string[]]$GradleArguments
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $GradleArguments) { throw 'Supply an explicit Gradle task.' }
$env:JAVA_HOME = $JavaHome
Push-Location "$repo/android"
try {
    & "$JavaHome/bin/java.exe" '-Dfile.encoding=UTF-8' -classpath "$repo/android/gradle/wrapper/gradle-wrapper.jar" org.gradle.wrapper.GradleWrapperMain @GradleArguments
    if ($LASTEXITCODE -ne 0) { throw "Gradle failed: $LASTEXITCODE" }
} finally { Pop-Location }
