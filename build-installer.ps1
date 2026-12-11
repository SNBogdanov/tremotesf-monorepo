<#
.SYNOPSIS
    Собирает MSI-установщик Tremotesf для Windows x86_64.

.DESCRIPTION
    Берёт глобальный лок сборки, собирает Release-сборку desktop-приложения
    (TREMOTESF_DEV_BUILD=OFF, то есть обычную, а не dev), раскладывает
    runtime-ресурсы и упаковывает всё в MSI через CPack (генератор WIX).
    Процесс и дочерние команды работают с пониженным приоритетом, лог пишется
    в build\logs.

    Установка MSI в систему в задачу не входит: скрипт только собирает файл.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\build-installer.ps1
#>
[CmdletBinding()]
param()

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
$vcpkgRoot = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { Join-Path $env:USERPROFILE 'Documents\Projects\vcpkg' }
$buildDir = Join-Path $repoRoot 'desktop\out\build\windows-x86_64-msvc-vcpkg'
$exeDir = Join-Path $buildDir 'src\Release'

function Find-VcVarsPath {
    $programFilesX86 = ${env:ProgramFiles(x86)}
    if ($programFilesX86) {
        $vswhere = Join-Path $programFilesX86 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $previousPreference = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            try {
                $installation = (& $vswhere -products '*' -requires 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64' -latest -property installationPath | Out-String).Trim()
            } finally {
                $ErrorActionPreference = $previousPreference
            }
            if ($installation) {
                $candidate = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
                if (Test-Path -LiteralPath $candidate) { return $candidate }
            }
        }
    }
    $fallbacks = @(
        'C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat'
    )
    foreach ($fallback in $fallbacks) {
        if (Test-Path -LiteralPath $fallback) { return $fallback }
    }
    throw 'vcvars64.bat не найден. Установите Visual Studio с workload C++: .\setup-build-env.ps1 -Install'
}
$vcvars = Find-VcVarsPath

function Find-CMakeDirectory {
    if ($env:ProgramFiles) {
        $candidate = Join-Path $env:ProgramFiles 'CMake\bin\cmake.exe'
        if (Test-Path -LiteralPath $candidate) { return (Split-Path -Parent $candidate) }
    }
    $command = Get-Command 'cmake.exe' -ErrorAction SilentlyContinue
    if ($command) { return (Split-Path -Parent $command.Source) }
    throw 'cmake.exe не найден. Запустите .\setup-build-env.ps1 -Install'
}
$cmakeBin = Find-CMakeDirectory

$logDir = Join-Path $repoRoot 'build\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$logPath = Join-Path $logDir ('installer-build-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')

function Copy-Tree([string]$Source, [string]$Destination) {
    robocopy $Source $Destination /E /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) {
        throw "robocopy $Source -> $Destination завершился с кодом $LASTEXITCODE"
    }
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
    & powershell -NoProfile -ExecutionPolicy Bypass -File $lockScript acquire -Project tremotesf -Kind desktop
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

    # CPack WIX ищет wix.exe: dotnet-инструменты лежат в профиле пользователя и
    # в профиле системной учётки, под которой тоже иногда запускаются сборки.
    $env:VCPKG_ROOT = $vcpkgRoot
    $env:PATH = "$cmakeBin;C:\Windows\ServiceProfiles\LocalService\.dotnet\tools;$env:USERPROFILE\.dotnet\tools;$vcpkgRoot;$env:PATH"
    $wixDir = Join-Path $env:USERPROFILE 'Documents\Projects\_tools\wix4'
    if (Test-Path -LiteralPath (Join-Path $wixDir 'wix.exe')) {
        $env:PATH = "$wixDir;$env:PATH"
    }

    Write-Host '=== CONFIGURE + BUILD (TREMOTESF_DEV_BUILD=OFF) ==='
    $configureAndBuild = "call `"$vcvars`" >nul" +
        " && cmake --preset windows-x86_64-msvc-vcpkg -S desktop" +
        " -DTREMOTESF_DEV_BUILD=OFF" +
        " -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=ProgramDatabase" +
        " -DCMAKE_EXE_LINKER_FLAGS_RELEASE=`"/INCREMENTAL:NO /DEBUG`"" +
        " && cmake --build `"$buildDir`" --config Release --parallel 6"

    Push-Location -LiteralPath $repoRoot
    try {
        & cmd /d /s /c $configureAndBuild
        $buildExitCode = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($buildExitCode -ne 0) {
        throw "Сборка завершилась с кодом $buildExitCode"
    }

    Write-Host '=== INSTALL RUNTIME RESOURCES ==='
    $breezePath = Join-Path $buildDir 'data\breeze-icons-6.31.0'
    & cmake "-DCMAKE_INSTALL_PREFIX=$exeDir" '-DTREMOTESF_EXTERNAL_RESOURCES_PATH=.' `
        "-Dbreeze_extracted_path=$breezePath" -P (Join-Path $repoRoot 'desktop\data\InstallBreezeIcons.cmake') | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "InstallBreezeIcons.cmake завершился с кодом $LASTEXITCODE"
    }

    Copy-Tree (Join-Path $repoRoot 'desktop\data\icons\hicolor') (Join-Path $exeDir 'icons\hicolor')
    Copy-Tree (Join-Path $repoRoot 'desktop\data\icons\color') (Join-Path $exeDir 'icons\color')
    Copy-Item (Join-Path $repoRoot 'desktop\data\tremotesf-copy-profile.ps1') $exeDir -Force
    Copy-Item (Join-Path $buildDir 'data\hicolor\index.theme') (Join-Path $exeDir 'icons\hicolor\index.theme') -Force
    Copy-Tree (Join-Path $repoRoot 'desktop\vcpkg-installed\x64-windows-static\translations\Qt6') `
        (Join-Path $exeDir 'qt-translations')

    Write-Host '=== PACK MSI (CPack WIX) ==='
    & (Join-Path $cmakeBin 'cpack.exe') --config (Join-Path $buildDir 'CPackConfig.cmake') -G WIX -C Release
    if ($LASTEXITCODE -ne 0) {
        throw "CPack завершился с кодом $LASTEXITCODE"
    }

    $msi = Get-ChildItem -LiteralPath $buildDir -Filter '*.msi' -Recurse |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $msi) {
        throw "CPack не создал MSI в $buildDir"
    }

    Write-Host ''
    Write-Host "Готово: $($msi.FullName)"
    Write-Host "Изменён: $($msi.LastWriteTime), размер: $($msi.Length) байт"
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
