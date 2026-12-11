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
$lockCandidates = @(
    (Join-Path $env:USERPROFILE '.config\opencode\bin\build-lock.ps1'),
    'C:\Users\SERGEYBO\.config\opencode\bin\build-lock.ps1',
    'C:\Windows\ServiceProfiles\LocalService\.config\opencode\bin\build-lock.ps1'
)
if ($env:OPENCODE_BUILD_LOCK) { $lockCandidates = @($env:OPENCODE_BUILD_LOCK) + $lockCandidates }
$lockScript = $null
foreach ($candidate in $lockCandidates) {
    if (Test-Path -LiteralPath $candidate) { $lockScript = $candidate; break }
}
if (-not $lockScript) { $lockScript = $lockCandidates[0] }
$androidDir = Join-Path $repoRoot 'android'

function Test-Jdk21 {
    param([string]$Path)
    $java = Join-Path $Path 'bin\java.exe'
    if (-not (Test-Path -LiteralPath $java)) { return $false }
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = (& $java -version 2>&1 | Out-String)
    } finally {
        $ErrorActionPreference = $previous
    }
    return ($output -match 'version "21[\.\"]')
}

function Find-JavaHome {
    if ($env:JAVA_HOME -and (Test-Jdk21 $env:JAVA_HOME)) { return $env:JAVA_HOME }
    $jdkRoot = Join-Path $env:USERPROFILE 'Documents\Projects\_tools\jdk21'
    $candidates = @((Join-Path $jdkRoot 'current'))
    if (Test-Path -LiteralPath $jdkRoot) {
        Get-ChildItem -LiteralPath $jdkRoot -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | ForEach-Object { $candidates += $_.FullName }
    }
    if ($env:ProgramFiles) {
        $adoptium = Join-Path $env:ProgramFiles 'Eclipse Adoptium'
        if (Test-Path -LiteralPath $adoptium) {
            Get-ChildItem -LiteralPath $adoptium -Directory -Filter 'jdk-21*' -ErrorAction SilentlyContinue |
                ForEach-Object { $candidates += $_.FullName }
        }
    }
    foreach ($candidate in $candidates) {
        if (Test-Jdk21 $candidate) { return $candidate }
    }
    throw 'JDK 21 не найден. Запустите .\setup-build-env.ps1 -Install'
}

function Find-AndroidSdkPath {
    $candidates = @()
    if ($env:ANDROID_HOME) { $candidates += $env:ANDROID_HOME }
    if ($env:ANDROID_SDK_ROOT) { $candidates += $env:ANDROID_SDK_ROOT }
    $candidates += (Join-Path $env:USERPROFILE 'Documents\Projects\_tools\android-sdk')
    if ($env:LOCALAPPDATA) { $candidates += (Join-Path $env:LOCALAPPDATA 'Android\Sdk') }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath (Join-Path $candidate 'platform-tools\adb.exe'))) { return $candidate }
    }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) { return $candidate }
    }
    throw 'Android SDK не найден. Запустите .\setup-build-env.ps1 -Install'
}

$javaHome = Find-JavaHome
$androidSdk = Find-AndroidSdkPath

$logDir = Join-Path $repoRoot 'build\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$logPath = Join-Path $logDir ('android-build-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')

function ConvertTo-TaskPart([string]$Value) {
    return $Value.Substring(0, 1).ToUpperInvariant() + $Value.Substring(1)
}

# --- Глобальный лок: есть только в окружении opencode, на обычной машине его нет ---
$lockAcquired = $false
if (-not (Test-Path -LiteralPath $lockScript)) {
    $lockDir = Split-Path -Parent $lockScript
    $source = @(Join-Path $lockDir 'build-lock.copy.ps1') + @(
        Get-ChildItem -LiteralPath $lockDir -Filter 'build-lock.backup-*.ps1' -ErrorAction SilentlyContinue |
            Sort-Object LastWriteTime -Descending | ForEach-Object FullName
    ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if ($source) {
        Copy-Item -LiteralPath $source -Destination $lockScript
        Write-Host "build-lock.ps1 восстановлен из $source"
    } else {
        Write-Warning "Глобальный build-lock.ps1 не найден ($lockScript) — собираю без глобального лока."
        $lockScript = $null
    }
}

if ($lockScript) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File $lockScript acquire -Project tremotesf -Kind android
    $lockExitCode = $LASTEXITCODE
    if ($lockExitCode -eq 2) {
        Write-Host 'Лок сборки занят другой сборкой — ничего не собираю.'
        exit 2
    }
    if ($lockExitCode -ne 0) {
        throw "Не удалось взять лок сборки (exit $lockExitCode)"
    }
    $lockAcquired = $true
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
    if ($lockAcquired) {
        & powershell -NoProfile -ExecutionPolicy Bypass -File $lockScript release -Project tremotesf | Out-Null
    }
}

exit $exitCode
