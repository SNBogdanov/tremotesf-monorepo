<#
.SYNOPSIS
    Собирает Android-версию Tremotesf (Gradle).

.DESCRIPTION
    Берёт глобальный лок сборки и запускает Gradle-задачу выбранного flavor
    и типа сборки с пониженным приоритетом процесса и ограниченным
    параллелизмом. Лог пишется в build\logs.

    Debug-сборки подписываются тем же release-ключом, что и release (если
    secrets\keystore.properties на месте), поэтому ставятся поверх
    установленного приложения без удаления и потери данных.

.PARAMETER Flavor
    google (по умолчанию) или fdroid.

.PARAMETER BuildType
    debug (по умолчанию) или release.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\build-android.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\build-android.ps1 -Flavor fdroid -BuildType release
#>
[CmdletBinding()]
param(
    [ValidateSet('google', 'fdroid')]
    [string]$Flavor = 'google',

    [ValidateSet('debug', 'release')]
    [string]$BuildType = 'debug'
)

$ErrorActionPreference = 'Stop'

$repoRoot = $PSScriptRoot
$lockScript = 'C:\Users\SERGEYBO\.config\opencode\bin\build-lock.ps1'
$javaHome = 'C:\Users\SERGEYBO\Documents\Projects\_tools\jdk21\jdk-21.0.13+9'
$androidSdk = 'C:\Users\SERGEYBO\Documents\Projects\_tools\android-sdk'
$androidDir = Join-Path $repoRoot 'android'

$logDir = Join-Path $repoRoot 'build\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$logPath = Join-Path $logDir ('android-build-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')

function ConvertTo-TaskPart([string]$Value) {
    return $Value.Substring(0, 1).ToUpperInvariant() + $Value.Substring(1)
}

# --- Глобальный лок: одна сборка одновременно во всём окружении ---
if (-not (Test-Path -LiteralPath $lockScript)) {
    $lockDir = Split-Path -Parent $lockScript
    $source = @(Join-Path $lockDir 'build-lock.copy.ps1') + @(
        Get-ChildItem -LiteralPath $lockDir -Filter 'build-lock.backup-*.ps1' -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending | ForEach-Object FullName
    ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $source) {
        throw "Не найден $lockScript и нет копии для восстановления"
    }
    Copy-Item -LiteralPath $source -Destination $lockScript
    Write-Host "build-lock.ps1 восстановлен из $source"
}

& powershell -NoProfile -ExecutionPolicy Bypass -File $lockScript acquire -Project tremotesf -Kind android
$lockExitCode = $LASTEXITCODE
if ($lockExitCode -eq 2) {
    Write-Host 'Лок сборки занят другой сборкой — ничего не собираю.'
    exit 2
}
if ($lockExitCode -ne 0) {
    throw "Не удалось взять лок сборки (exit $lockExitCode)"
}

$process = [System.Diagnostics.Process]::GetCurrentProcess()
$originalPriority = $process.PriorityClass
$process.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::BelowNormal

$transcriptStarted = $false
$exitCode = 0
try {
    try {
        Start-Transcript -Path $logPath -Force | Out-Null
        $transcriptStarted = $true
    } catch {
        Write-Warning "Не удалось писать лог в файл: $($_.Exception.Message)"
    }

    if (-not (Test-Path -LiteralPath $javaHome)) {
        throw "Не найден JDK: $javaHome"
    }
    if (-not (Test-Path -LiteralPath $androidSdk)) {
        throw "Не найден Android SDK: $androidSdk"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $androidDir 'gradlew.bat'))) {
        throw "Не найден gradlew.bat в $androidDir"
    }

    $env:JAVA_HOME = $javaHome
    $env:ANDROID_HOME = $androidSdk
    $env:ANDROID_SDK_ROOT = $androidSdk
    $env:PATH = "$javaHome\bin;$env:PATH"

    $task = ':app:assemble' + (ConvertTo-TaskPart $Flavor) + (ConvertTo-TaskPart $BuildType)
    Write-Host "=== GRADLE $task ==="

    Push-Location -LiteralPath $androidDir
    try {
        & .\gradlew.bat $task --console=plain --max-workers=4 --no-parallel
        $buildExitCode = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($buildExitCode -ne 0) {
        throw "Gradle завершился с кодом $buildExitCode"
    }

    $apk = Join-Path $androidDir "app\build\outputs\apk\$Flavor\$BuildType\app-$Flavor-$BuildType.apk"
    if (-not (Test-Path -LiteralPath $apk)) {
        throw "APK не найден: $apk"
    }
    $apkItem = Get-Item $apk
    $versionName = (Select-String -LiteralPath (Join-Path $androidDir 'app\build.gradle.kts') `
        -Pattern '^\s*versionName\s*=\s*"([^"]+)"' | Select-Object -First 1).Matches.Groups[1].Value

    Write-Host ''
    Write-Host "Готово: $($apkItem.FullName)"
    Write-Host "Версия: $versionName, изменён: $($apkItem.LastWriteTime), размер: $($apkItem.Length) байт"
    Write-Host "Лог: $logPath"
} catch {
    Write-Error $_
    $exitCode = 1
} finally {
    if ($transcriptStarted) {
        Stop-Transcript | Out-Null
    }
    $process.PriorityClass = $originalPriority
    & powershell -NoProfile -ExecutionPolicy Bypass -File $lockScript release -Project tremotesf | Out-Null
}

exit $exitCode
