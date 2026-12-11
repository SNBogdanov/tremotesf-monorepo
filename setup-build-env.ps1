<#
.SYNOPSIS
    Проверяет окружение для сборки Tremotesf и при -Install доустанавливает недостающее.

.DESCRIPTION
    Проверяет системные (PATH, Program Files, реестр) и локальные (каталоги проекта)
    инструменты для двух целей:

      desktop — Visual Studio с MSVC, CMake >= 3.31, Ninja, Git, vcpkg, .NET SDK, WiX;
      android — JDK 21, Android SDK (cmdline-tools, platform-tools, platform, build-tools).

    Без -Install скрипт только отчитывается и возвращает 0 (всё на месте) или 1.
    С -Install он доустанавливает отсутствующее, принимает лицензии Android SDK,
    прописывает пользовательские переменные окружения (VCPKG_ROOT, JAVA_HOME,
    ANDROID_HOME, ANDROID_SDK_ROOT, PATH) и в конце повторяет проверку.

    Установка идёт двумя путями: winget, если он есть и работает, иначе прямые
    загрузки с официальных адресов (GitHub releases, cmake.org через GitHub,
    Adoptium API, dl.google.com, aka.ms для Visual Studio). Поэтому скрипт
    рассчитан и на чистую Windows без winget.

    Для установки Visual Studio, CMake и .NET SDK нужны права администратора:
    без них скрипт сам перезапустится с повышением (UAC), если не указан -NoElevate.

.PARAMETER Install
    Установить недостающие компоненты. Без этого ключа выполняется только проверка.

.PARAMETER DesktopOnly
    Проверять/устанавливать только компоненты desktop-сборки.

.PARAMETER AndroidOnly
    Проверять/устанавливать только компоненты Android-сборки.

.PARAMETER NoElevate
    Не перезапускать скрипт с правами администратора. Тогда установка компонентов,
    требующих elevation, завершится ошибкой с инструкцией.

.PARAMETER LogPath
    Путь к логу. По умолчанию build\logs\setup-<дата-время>.log.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\setup-build-env.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\setup-build-env.ps1 -Install

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\setup-build-env.ps1 -Install -AndroidOnly
#>
[CmdletBinding()]
param(
    [switch]$Install,
    [switch]$DesktopOnly,
    [switch]$AndroidOnly,
    [switch]$NoElevate,
    [string]$LogPath
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
} catch {
}

if ($DesktopOnly -and $AndroidOnly) {
    throw 'Нельзя указывать одновременно -DesktopOnly и -AndroidOnly'
}
$needDesktop = -not $AndroidOnly
$needAndroid = -not $DesktopOnly

$repoRoot = $PSScriptRoot
$userRoot = $env:USERPROFILE
$projectsRoot = Join-Path $userRoot 'Documents\Projects'
$toolsDir = Join-Path $projectsRoot '_tools'
$vcpkgDir = Join-Path $projectsRoot 'vcpkg'
$jdkRoot = Join-Path $toolsDir 'jdk21'
$androidSdkDir = Join-Path $toolsDir 'android-sdk'

$minCmakeVersion = [version]'3.31.0'
$requiredJdkMajor = 21
$minDotnetMajor = 8

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$isAdmin = ([Security.Principal.WindowsPrincipal]$identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $LogPath) {
    $logDir = Join-Path $repoRoot 'build\logs'
    $LogPath = Join-Path $logDir ('setup-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')
}
$logDir = Split-Path -Parent $LogPath
if ($logDir -and -not [IO.Path]::IsPathRooted($LogPath)) {
    $LogPath = Join-Path (Get-Location).Path $LogPath
    $logDir = Split-Path -Parent $LogPath
}
if ($logDir -and -not (Test-Path -LiteralPath $logDir)) {
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
}

# --- Повышение прав: установка VS/CMake/.NET требует администратора ---
if ($Install -and -not $isAdmin -and -not $NoElevate) {
    Write-Host 'Для установки нужны права администратора, перезапускаю с повышением (UAC)...'
    $argumentLine = '-NoProfile -ExecutionPolicy Bypass -File "{0}" -Install -LogPath "{1}"' -f $PSCommandPath, $LogPath
    if ($DesktopOnly) { $argumentLine += ' -DesktopOnly' }
    if ($AndroidOnly) { $argumentLine += ' -AndroidOnly' }
    if ($NoElevate) { $argumentLine += ' -NoElevate' }
    try {
        $elevated = Start-Process -FilePath 'powershell.exe' -ArgumentList $argumentLine -Verb RunAs -Wait -PassThru
        exit $elevated.ExitCode
    } catch {
        throw "Не удалось повысить права: $($_.Exception.Message). Запустите скрипт из консоли администратора или укажите -NoElevate."
    }
}

$transcriptStarted = $false
try {
    Start-Transcript -Path $LogPath -Force | Out-Null
    $transcriptStarted = $true
} catch {
    Write-Warning "Не удалось писать лог в файл: $($_.Exception.Message)"
}

# ---------------------------------------------------------------------------
# Общие помощники
# ---------------------------------------------------------------------------

$script:results = New-Object System.Collections.ArrayList

function Add-Result {
    param(
        [string]$Name,
        [bool]$Ok,
        [string]$Detail,
        [bool]$Required = $true
    )
    [void]$script:results.Add([pscustomobject]@{
        Name = $Name
        Ok = $Ok
        Detail = $Detail
        Required = $Required
    })
}

function Find-ExistingPath {
    param([string[]]$Candidates)
    foreach ($candidate in $Candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            return $candidate
        }
    }
    return $null
}

function Get-CommandPath {
    param([string]$Name)
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    return $null
}

# Запуск native-команды с объединением stderr и stdout. В PowerShell 5.1 при
# $ErrorActionPreference = 'Stop' любой вывод в stderr от native-команды
# превращается в исключение, поэтому внутри помощника ошибки не останавливают скрипт.
function Invoke-NativeCapture {
    param([string]$FilePath, [string[]]$Arguments = @())
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        return (& $FilePath @Arguments 2>&1)
    } finally {
        $ErrorActionPreference = $previous
    }
}

function Invoke-NativeStream {
    param([string]$FilePath, [string[]]$Arguments = @(), [string]$InputText)
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($PSBoundParameters.ContainsKey('InputText')) {
            $InputText | & $FilePath @Arguments 2>&1 | ForEach-Object { Write-Host "    $_" }
        } else {
            & $FilePath @Arguments 2>&1 | ForEach-Object { Write-Host "    $_" }
        }
    } finally {
        $ErrorActionPreference = $previous
    }
}

function Test-VersionAtLeast {
    param([string]$VersionText, [version]$Minimum)
    if (-not $VersionText) { return $false }
    $match = [regex]::Match($VersionText, '(\d+(\.\d+){1,3})')
    if (-not $match.Success) { return $false }
    $parsed = $null
    if (-not [version]::TryParse($match.Groups[1].Value, [ref]$parsed)) { return $false }
    return $parsed -ge $Minimum
}

function Update-ProcessPath {
    $machinePath = [Environment]::GetEnvironmentVariable('PATH', 'Machine')
    $userPath = [Environment]::GetEnvironmentVariable('PATH', 'User')
    $env:PATH = (@($machinePath, $userPath) | Where-Object { $_ }) -join ';'
}

function Add-UserPathEntry {
    param([string]$Directory)
    if (-not $Directory) { return }
    $userPath = [Environment]::GetEnvironmentVariable('PATH', 'User')
    $parts = @($userPath -split ';' | Where-Object { $_ })
    if ($parts -notcontains $Directory) {
        $parts += $Directory
        [Environment]::SetEnvironmentVariable('PATH', ($parts -join ';'), 'User')
        Write-Host "  PATH += $Directory"
    }
}

function Set-UserEnvironmentVariable {
    param([string]$Name, [string]$Value)
    $current = [Environment]::GetEnvironmentVariable($Name, 'User')
    if ($current -ne $Value) {
        [Environment]::SetEnvironmentVariable($Name, $Value, 'User')
        Write-Host "  $Name=$Value"
    }
    Set-Item -Path "Env:$Name" -Value $Value -ErrorAction SilentlyContinue
}

function Set-DetectedEnvironment {
    if ($needDesktop) {
        $vcpkg = Get-VcpkgInfo
        if ($vcpkg) { Set-UserEnvironmentVariable 'VCPKG_ROOT' $vcpkg.Path }
    }
    if ($needAndroid) {
        $jdk = Find-Jdk
        if ($jdk) {
            Set-UserEnvironmentVariable 'JAVA_HOME' $jdk.Path
            Add-UserPathEntry (Join-Path $jdk.Path 'bin')
        }
        $sdk = Find-AndroidSdk
        if ($sdk) {
            Set-UserEnvironmentVariable 'ANDROID_HOME' $sdk.Path
            Set-UserEnvironmentVariable 'ANDROID_SDK_ROOT' $sdk.Path
            Add-UserPathEntry (Join-Path $sdk.Path 'platform-tools')
            Add-UserPathEntry (Join-Path $sdk.Path 'cmdline-tools\latest\bin')
        }
    }
}

function Invoke-Download {
    param([string]$Url, [string]$Destination)
    Write-Host "  Загрузка: $Url"
    Invoke-WebRequest -Uri $Url -OutFile $Destination -UseBasicParsing -TimeoutSec 900
    if (-not (Test-Path -LiteralPath $Destination)) {
        throw "Файл не загружен: $Destination"
    }
}

function Get-GitHubReleaseAssets {
    param([string]$Repository)
    $headers = @{ 'User-Agent' = 'tremotesf-setup-build-env' }
    $release = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/releases/latest" -Headers $headers -UseBasicParsing
    return $release.assets
}

function Test-PeFile {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    $stream = [IO.File]::OpenRead($Path)
    try {
        $bytes = New-Object byte[] 2
        if ($stream.Read($bytes, 0, 2) -ne 2) { return $false }
        return ($bytes[0] -eq 0x4D -and $bytes[1] -eq 0x5A)
    } finally {
        $stream.Dispose()
    }
}

function Get-FreeSpaceGb {
    param([string]$Path)
    $root = [IO.Path]::GetPathRoot($Path)
    if (-not $root) { return $null }
    $letter = $root.Substring(0, 1)
    $drive = Get-PSDrive -Name $letter -ErrorAction SilentlyContinue
    if ($drive) { return [math]::Round($drive.Free / 1GB, 1) }
    return $null
}

function Test-UrlReachable {
    param([string]$Url)
    try {
        Invoke-WebRequest -Uri $Url -Method Head -UseBasicParsing -TimeoutSec 20 | Out-Null
        return $true
    } catch {
        return $false
    }
}

# ---------------------------------------------------------------------------
# Обнаружение инструментов
# ---------------------------------------------------------------------------

function Get-VsInstallation {
    $programFilesX86 = ${env:ProgramFiles(x86)}
    if (-not $programFilesX86) { return $null }
    $vswhere = Join-Path $programFilesX86 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { return $null }
    $requires = 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64'
    $path = (Invoke-NativeCapture $vswhere @('-products', '*', '-requires', $requires, '-latest', '-property', 'installationPath') | Out-String).Trim()
    if (-not $path) { return $null }
    $version = (Invoke-NativeCapture $vswhere @('-products', '*', '-requires', $requires, '-latest', '-property', 'installationVersion') | Out-String).Trim()
    return @{
        Path = $path
        Version = $version
    }
}

function Get-CMakeInfo {
    $candidates = @()
    $onPath = Get-CommandPath 'cmake.exe'
    if ($onPath) { $candidates += $onPath }
    $programFiles = $env:ProgramFiles
    if ($programFiles) { $candidates += (Join-Path $programFiles 'CMake\bin\cmake.exe') }
    $cmake = Find-ExistingPath $candidates
    if (-not $cmake) { return $null }
    $output = @(Invoke-NativeCapture $cmake @('--version')) | Select-Object -First 1
    $match = [regex]::Match([string]$output, 'cmake version (\S+)')
    $version = ''
    if ($match.Success) { $version = $match.Groups[1].Value }
    return @{ Path = $cmake; Version = $version }
}

function Get-NinjaPath {
    $candidates = @()
    $onPath = Get-CommandPath 'ninja.exe'
    if ($onPath) { $candidates += $onPath }
    $vs = Get-VsInstallation
    if ($vs) {
        $candidates += (Join-Path $vs.Path 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe')
    }
    $candidates += (Join-Path $toolsDir 'ninja\ninja.exe')
    return Find-ExistingPath $candidates
}

function Get-GitPath {
    return Get-CommandPath 'git.exe'
}

function Get-VcpkgInfo {
    $candidates = @()
    if ($env:VCPKG_ROOT) { $candidates += $env:VCPKG_ROOT }
    $candidates += $vcpkgDir
    $candidates += 'C:\vcpkg'
    $candidates += 'C:\dev\vcpkg'
    foreach ($candidate in $candidates) {
        $exe = Join-Path $candidate 'vcpkg.exe'
        if (Test-Path -LiteralPath $exe) {
            $version = @(Invoke-NativeCapture $exe @('version')) | Select-Object -First 1
            return @{ Path = $candidate; Exe = $exe; Version = ([string]$version).Trim() }
        }
    }
    return $null
}

function Get-DotnetSdkVersions {
    $dotnet = Get-CommandPath 'dotnet.exe'
    if (-not $dotnet) { return @() }
    $lines = Invoke-NativeCapture $dotnet @('--list-sdks')
    $versions = @()
    foreach ($line in @($lines)) {
        $match = [regex]::Match([string]$line, '^(\d+\.\d+\.\d+)')
        if ($match.Success) { $versions += $match.Groups[1].Value }
    }
    return $versions
}

function Get-WixInfo {
    $candidates = @()
    $onPath = Get-CommandPath 'wix.exe'
    if ($onPath) { $candidates += $onPath }
    if ($env:USERPROFILE) { $candidates += (Join-Path $env:USERPROFILE '.dotnet\tools\wix.exe') }
    $candidates += (Join-Path $toolsDir 'wix4\wix.exe')
    $candidates += (Join-Path $toolsDir 'wix\wix.exe')
    $wix = Find-ExistingPath $candidates
    if (-not $wix) { return $null }
    $version = @(Invoke-NativeCapture $wix @('--version')) | Select-Object -First 1
    return @{ Path = $wix; Version = ([string]$version).Trim() }
}

function Get-JdkInfo {
    param([string]$JdkHome)
    if (-not $JdkHome) { return $null }
    $java = Join-Path $JdkHome 'bin\java.exe'
    if (-not (Test-Path -LiteralPath $java)) { return $null }
    $output = (Invoke-NativeCapture $java @('-version') | Out-String)
    $match = [regex]::Match($output, 'version "(\d+)')
    if (-not $match.Success) { return $null }
    $versionLine = @($output -split "`r?`n" | Where-Object { $_ -match 'version "\d' } | ForEach-Object { $_.Trim() }) | Select-Object -First 1
    $versionLine = ($versionLine -replace '^.*?(openjdk version|java version)', '$1').Trim()
    return @{ Path = $JdkHome; Major = [int]$match.Groups[1].Value; Version = $versionLine }
}

function Find-Jdk {
    $candidates = New-Object System.Collections.ArrayList
    if ($env:JAVA_HOME) { [void]$candidates.Add($env:JAVA_HOME) }
    $current = Join-Path $jdkRoot 'current'
    [void]$candidates.Add($current)
    if (Test-Path -LiteralPath $jdkRoot) {
        Get-ChildItem -LiteralPath $jdkRoot -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            ForEach-Object { [void]$candidates.Add($_.FullName) }
    }
    $adoptium = Join-Path $env:ProgramFiles 'Eclipse Adoptium'
    if (Test-Path -LiteralPath $adoptium) {
        Get-ChildItem -LiteralPath $adoptium -Directory -Filter 'jdk-21*' -ErrorAction SilentlyContinue |
            ForEach-Object { [void]$candidates.Add($_.FullName) }
    }
    $microsoft = Join-Path $env:ProgramFiles 'Microsoft'
    if (Test-Path -LiteralPath $microsoft) {
        Get-ChildItem -LiteralPath $microsoft -Directory -Filter 'jdk-21*' -ErrorAction SilentlyContinue |
            ForEach-Object { [void]$candidates.Add($_.FullName) }
    }
    foreach ($candidate in $candidates) {
        $info = Get-JdkInfo $candidate
        if ($info -and $info.Major -eq $requiredJdkMajor) {
            return $info
        }
    }
    return $null
}

function Get-AndroidSdkInfo {
    param([string]$Path)
    if (-not $Path -or -not (Test-Path -LiteralPath $Path)) { return $null }
    $platforms = @()
    $platformsDir = Join-Path $Path 'platforms'
    if (Test-Path -LiteralPath $platformsDir) {
        $platforms = @(Get-ChildItem -LiteralPath $platformsDir -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
    }
    $buildTools = @()
    $buildToolsDir = Join-Path $Path 'build-tools'
    if (Test-Path -LiteralPath $buildToolsDir) {
        $buildTools = @(Get-ChildItem -LiteralPath $buildToolsDir -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
    }
    return @{
        Path = $Path
        HasCmdlineTools = (Test-Path -LiteralPath (Join-Path $Path 'cmdline-tools\latest\bin\sdkmanager.bat'))
        HasPlatformTools = (Test-Path -LiteralPath (Join-Path $Path 'platform-tools\adb.exe'))
        Platforms = $platforms
        BuildTools = $buildTools
    }
}

function Find-AndroidSdk {
    $candidates = @()
    if ($env:ANDROID_HOME) { $candidates += $env:ANDROID_HOME }
    if ($env:ANDROID_SDK_ROOT) { $candidates += $env:ANDROID_SDK_ROOT }
    $candidates += $androidSdkDir
    if ($env:LOCALAPPDATA) { $candidates += (Join-Path $env:LOCALAPPDATA 'Android\Sdk') }
    foreach ($candidate in $candidates) {
        $info = Get-AndroidSdkInfo $candidate
        if ($info) { return $info }
    }
    return $null
}

function Get-CompileSdkVersion {
    $toml = Join-Path $repoRoot 'android\gradle\libs.versions.toml'
    if (Test-Path -LiteralPath $toml) {
        $match = [regex]::Match((Get-Content -LiteralPath $toml -Raw), 'sdk-platform-compile\s*=\s*"(\d+)"')
        if ($match.Success) { return [int]$match.Groups[1].Value }
    }
    return 37
}

$compileSdk = Get-CompileSdkVersion
$requiredPlatformSuffix = "{0}" -f $compileSdk

# ---------------------------------------------------------------------------
# Проверки
# ---------------------------------------------------------------------------

function Invoke-Checks {
    $script:results.Clear()

    # Система
    $osVersion = [Environment]::OSVersion.Version
    Add-Result 'Windows 10/11 (x64)' ($osVersion.Major -ge 10 -and $env:PROCESSOR_ARCHITECTURE -eq 'AMD64') ("Windows {0}.{1}, {2}" -f $osVersion.Major, $osVersion.Minor, $env:PROCESSOR_ARCHITECTURE)
    Add-Result 'PowerShell 5.1+' ($PSVersionTable.PSVersion.Major -ge 5) ("$($PSVersionTable.PSVersion)")
    Add-Result 'Права администратора' $isAdmin ($(if ($isAdmin) { 'есть' } else { 'нет (нужны только для установки)' })) $false

    $longPaths = $null
    try {
        $longPaths = (Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' -Name 'LongPathsEnabled' -ErrorAction Stop).LongPathsEnabled
    } catch {
        $longPaths = $null
    }
    Add-Result 'Поддержка длинных путей' ($longPaths -eq 1) ("LongPathsEnabled={0}" -f $(if ($null -eq $longPaths) { 'не задано' } else { $longPaths })) $false

    $githubReachable = Test-UrlReachable 'https://github.com'
    $googleReachable = Test-UrlReachable 'https://dl.google.com/android/repository/repository2-3.xml'
    Add-Result 'Интернет (github.com)' $githubReachable 'HTTPS 443'
    Add-Result 'Интернет (dl.google.com)' $googleReachable 'HTTPS 443'

    $free = Get-FreeSpaceGb $projectsRoot
    if ($null -eq $free) { $free = Get-FreeSpaceGb $repoRoot }
    Add-Result 'Свободное место (>= 40 ГБ)' ($null -ne $free -and $free -ge 40) ("{0} ГБ на системном диске" -f $free) $false

    if ($needDesktop) {
        $vs = Get-VsInstallation
        if ($vs) {
            Add-Result 'Visual Studio (MSVC x64)' $true ("{0} ({1})" -f $vs.Version, $vs.Path)
        } else {
            Add-Result 'Visual Studio (MSVC x64)' $false 'не найден компонент VC.Tools.x86.x64'
        }

        $cmake = Get-CMakeInfo
        if ($cmake -and (Test-VersionAtLeast $cmake.Version $minCmakeVersion)) {
            Add-Result 'CMake >= 3.31' $true ("{0} ({1})" -f $cmake.Version, $cmake.Path)
        } elseif ($cmake) {
            Add-Result 'CMake >= 3.31' $false ("слишком старый: {0} ({1})" -f $cmake.Version, $cmake.Path)
        } else {
            Add-Result 'CMake >= 3.31' $false 'не найден'
        }

        $ninja = Get-NinjaPath
        Add-Result 'Ninja' ([bool]$ninja) $(if ($ninja) { $ninja } else { 'не найден' })

        $git = Get-GitPath
        Add-Result 'Git' ([bool]$git) $(if ($git) { $git } else { 'не найден' })

        $vcpkg = Get-VcpkgInfo
        Add-Result 'vcpkg' ([bool]$vcpkg) $(if ($vcpkg) { "$($vcpkg.Version) ($($vcpkg.Path))" } else { "не найден (ожидается $vcpkgDir)" })

        $dotnetVersions = Get-DotnetSdkVersions
        $dotnetOk = $false
        foreach ($version in $dotnetVersions) {
            if ([int]($version.Split('.')[0]) -ge $minDotnetMajor) { $dotnetOk = $true }
        }
        Add-Result '.NET SDK >= 8 (для WiX)' $dotnetOk $(if ($dotnetVersions.Count -gt 0) { ($dotnetVersions -join ', ') } else { 'не найден' })
    }

    if ($needAndroid) {
        $jdk = Find-Jdk
        if ($jdk) {
            Add-Result 'JDK 21' $true ("{0} ({1})" -f $jdk.Version, $jdk.Path)
        } else {
            Add-Result 'JDK 21' $false 'не найден'
        }

        $sdk = Find-AndroidSdk
        if (-not $sdk) {
            Add-Result 'Android SDK' $false "не найден (ожидается $androidSdkDir)"
        } else {
            Add-Result 'Android SDK: cmdline-tools' $sdk.HasCmdlineTools $sdk.Path
            Add-Result 'Android SDK: platform-tools' $sdk.HasPlatformTools $sdk.Path
            $platformOk = $false
            foreach ($platform in $sdk.Platforms) {
                if ($platform -match "^android-$requiredPlatformSuffix(\.\d+)?$") { $platformOk = $true }
            }
            Add-Result "Android SDK: platform android-$compileSdk" $platformOk ($(if ($sdk.Platforms.Count -gt 0) { $sdk.Platforms -join ', ' } else { 'нет установленных platform' }))
            Add-Result 'Android SDK: build-tools' ($sdk.BuildTools.Count -gt 0) ($(if ($sdk.BuildTools.Count -gt 0) { $sdk.BuildTools -join ', ' } else { 'нет установленных build-tools' }))
        }
    }

    if ($needDesktop) {
        $wix = Get-WixInfo
        Add-Result 'WiX (для MSI)' ([bool]$wix) $(if ($wix) { "$($wix.Version) ($($wix.Path))" } else { 'не найден' })
    }
}

function Write-Report {
    Write-Host ''
    Write-Host '================ Итог проверки ================'
    $missing = 0
    $warnings = 0
    foreach ($result in $script:results) {
        if ($result.Ok) {
            $status = 'OK   '
        } elseif ($result.Required) {
            $status = 'НЕТ  '
            $missing++
        } else {
            $status = 'ВНИМ.'
            $warnings++
        }
        Write-Host ("{0} {1,-38} {2}" -f $status, $result.Name, $result.Detail)
    }
    Write-Host '==============================================='
    if ($missing -eq 0) {
        Write-Host "Все обязательные компоненты на месте (предупреждений: $warnings)."
    } else {
        Write-Host "Отсутствуют обязательные компоненты: $missing. Предупреждений: $warnings."
    }
    return $missing
}

# ---------------------------------------------------------------------------
# Установка
# ---------------------------------------------------------------------------

$script:wingetPath = $null
$script:wingetVersion = $null
$wingetCommand = Get-Command 'winget.exe' -ErrorAction SilentlyContinue
if ($wingetCommand) {
    try {
        $wingetOutput = Invoke-NativeCapture $wingetCommand.Source @('--version')
        if ($LASTEXITCODE -eq 0) {
            $script:wingetPath = $wingetCommand.Source
            $script:wingetVersion = ((@($wingetOutput) | ForEach-Object { [string]$_ }) -join ' ').Trim()
        }
    } catch {
        $script:wingetPath = $null
    }
}

function Install-WithWinget {
    param([string]$Id, [string[]]$ExtraArguments)
    if (-not $script:wingetPath) { return $false }
    $arguments = @(
        'install', '--id', $Id, '-e',
        '--accept-package-agreements', '--accept-source-agreements',
        '--silent', '--disable-interactivity'
    )
    if ($ExtraArguments) { $arguments += $ExtraArguments }
    Write-Host "  winget: $Id"
    Invoke-NativeStream -FilePath $script:wingetPath -Arguments $arguments
    return ($LASTEXITCODE -eq 0)
}

function Install-Git {
    if (Install-WithWinget -Id 'Git.Git') {
        Update-ProcessPath
        if (Get-GitPath) { return }
    }
    Write-Host '  Установка Git через официальный установщик'
    $assets = Get-GitHubReleaseAssets 'git-for-windows/git'
    $asset = $assets | Where-Object { $_.name -match '^Git-.*-64-bit\.exe$' } | Select-Object -First 1
    if (-not $asset) { throw 'Не найден установщик Git на GitHub' }
    $installer = Join-Path $env:TEMP $asset.name
    Invoke-Download $asset.browser_download_url $installer
    $process = Start-Process -FilePath $installer -ArgumentList '/VERYSILENT', '/NORESTART', '/NOCANCEL', '/SP-' -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "Установщик Git завершился с кодом $($process.ExitCode)" }
    Update-ProcessPath
}

function Install-VisualStudio {
    $packages = @(
        @{ Id = 'Microsoft.VisualStudio.2026.BuildTools'; Workload = 'Microsoft.VisualStudio.Workload.VCTools' },
        @{ Id = 'Microsoft.VisualStudio.2026.Professional'; Workload = 'Microsoft.VisualStudio.Workload.NativeDesktop' },
        @{ Id = 'Microsoft.VisualStudio.2022.BuildTools'; Workload = 'Microsoft.VisualStudio.Workload.VCTools' },
        @{ Id = 'Microsoft.VisualStudio.2022.Professional'; Workload = 'Microsoft.VisualStudio.Workload.NativeDesktop' }
    )
    foreach ($package in $packages) {
        $override = "--wait --quiet --norestart --add $($package.Workload) --includeRecommended"
        if (Install-WithWinget -Id $package.Id -ExtraArguments @('--override', $override)) {
            if (Get-VsInstallation) { return }
        }
    }

    Write-Host '  winget не справился, пробую официальный bootstrapper Visual Studio'
    $urls = @(
        'https://aka.ms/vs/18/release/vs_BuildTools.exe',
        'https://aka.ms/vs/18/stable/vs_BuildTools.exe',
        'https://aka.ms/vs/17/release/vs_BuildTools.exe'
    )
    $bootstrapper = Join-Path $env:TEMP 'vs_buildtools.exe'
    $curl = Get-CommandPath 'curl.exe'
    $downloaded = $false
    foreach ($url in $urls) {
        if (Test-Path -LiteralPath $bootstrapper) { Remove-Item -LiteralPath $bootstrapper -Force }
        try {
            if ($curl) {
                $effectiveUrl = (Invoke-NativeCapture $curl @('-sS', '-L', '--max-time', '900', '-o', $bootstrapper, '-w', '%{url_effective}', $url) | Out-String).Trim()
                if ($LASTEXITCODE -ne 0 -or -not $effectiveUrl -or $effectiveUrl -match 'bing\.com') { continue }
            } else {
                Invoke-WebRequest -Uri $url -OutFile $bootstrapper -UseBasicParsing -TimeoutSec 900
            }
        } catch {
            continue
        }
        if ((Test-Path -LiteralPath $bootstrapper) -and (Get-Item $bootstrapper).Length -gt 1MB -and (Test-PeFile $bootstrapper)) {
            Write-Host "  Использую $url"
            $downloaded = $true
            break
        }
    }
    if (-not $downloaded) {
        throw 'Не удалось скачать bootstrapper Visual Studio. Установите Visual Studio вручную: https://visualstudio.microsoft.com/downloads/ (workload "Desktop development with C++" / VCTools)'
    }
    $process = Start-Process -FilePath $bootstrapper -ArgumentList '--wait', '--quiet', '--norestart', '--add', 'Microsoft.VisualStudio.Workload.VCTools', '--includeRecommended' -Wait -PassThru
    if ($process.ExitCode -ne 0 -and $process.ExitCode -ne 3010) {
        throw "Установщик Visual Studio завершился с кодом $($process.ExitCode)"
    }
}

function Install-CMake {
    if (Install-WithWinget -Id 'Kitware.CMake') {
        Update-ProcessPath
        $info = Get-CMakeInfo
        if ($info -and (Test-VersionAtLeast $info.Version $minCmakeVersion)) { return }
    }
    Write-Host '  Установка CMake из официального MSI'
    $assets = Get-GitHubReleaseAssets 'Kitware/CMake'
    $asset = $assets | Where-Object { $_.name -match '^cmake-.*-windows-x86_64\.msi$' } | Select-Object -First 1
    if (-not $asset) { throw 'Не найден MSI CMake на GitHub' }
    $msi = Join-Path $env:TEMP $asset.name
    Invoke-Download $asset.browser_download_url $msi
    $process = Start-Process -FilePath 'msiexec.exe' -ArgumentList @('/i', $msi, '/qn', '/norestart', 'ADD_CMAKE_TO_PATH=System') -Wait -PassThru
    if ($process.ExitCode -ne 0 -and $process.ExitCode -ne 3010) {
        throw "Установщик CMake завершился с кодом $($process.ExitCode)"
    }
    Update-ProcessPath
}

function Install-Ninja {
    if (Install-WithWinget -Id 'Ninja-build.Ninja') {
        Update-ProcessPath
        if (Get-NinjaPath) { return }
    }
    Write-Host '  Установка Ninja в локальный каталог инструментов'
    $assets = Get-GitHubReleaseAssets 'ninja-build/ninja'
    $asset = $assets | Where-Object { $_.name -eq 'ninja-win.zip' } | Select-Object -First 1
    if (-not $asset) { throw 'Не найден ninja-win.zip на GitHub' }
    $zip = Join-Path $env:TEMP 'ninja-win.zip'
    Invoke-Download $asset.browser_download_url $zip
    $target = Join-Path $toolsDir 'ninja'
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    Expand-Archive -LiteralPath $zip -DestinationPath $target -Force
    Add-UserPathEntry $target
}

function Install-Vcpkg {
    New-Item -ItemType Directory -Force -Path $projectsRoot | Out-Null
    $git = Get-GitPath
    if (-not $git) { throw 'Для установки vcpkg нужен Git' }
    if (-not (Test-Path -LiteralPath $vcpkgDir)) {
        Write-Host "  git clone vcpkg -> $vcpkgDir"
        Invoke-NativeStream -FilePath $git -Arguments @('clone', '--depth', '1', 'https://github.com/microsoft/vcpkg.git', $vcpkgDir)
        if ($LASTEXITCODE -ne 0) { throw "git clone vcpkg завершился с кодом $LASTEXITCODE" }
    }
    $bootstrap = Join-Path $vcpkgDir 'bootstrap-vcpkg.bat'
    if (-not (Test-Path -LiteralPath $bootstrap)) { throw "Не найден $bootstrap" }
    Write-Host '  bootstrap-vcpkg.bat -disableMetrics'
    Invoke-NativeStream -FilePath $bootstrap -Arguments @('-disableMetrics')
    if ($LASTEXITCODE -ne 0) { throw "bootstrap-vcpkg завершился с кодом $LASTEXITCODE" }
}

function Install-DotnetSdk {
    $sdkVersions = Get-DotnetSdkVersions
    foreach ($version in $sdkVersions) {
        if ([int]($version.Split('.')[0]) -ge $minDotnetMajor) { return }
    }
    $ids = @('Microsoft.DotNet.SDK.10', 'Microsoft.DotNet.SDK.9', 'Microsoft.DotNet.SDK.8')
    foreach ($id in $ids) {
        if (Install-WithWinget -Id $id) {
            Update-ProcessPath
            $sdkVersions = Get-DotnetSdkVersions
            if ($sdkVersions.Count -gt 0) { return }
        }
    }
    Write-Host '  Установка .NET SDK через dotnet-install.ps1'
    $script = Join-Path $env:TEMP 'dotnet-install.ps1'
    Invoke-Download 'https://dot.net/v1/dotnet-install.ps1' $script
    $dotnetDir = Join-Path $toolsDir 'dotnet'
    Invoke-NativeStream -FilePath 'powershell.exe' -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $script, '-Channel', '10.0', '-InstallDir', $dotnetDir)
    if ($LASTEXITCODE -ne 0) { throw ".NET SDK не установлен (код $LASTEXITCODE)" }
    Add-UserPathEntry $dotnetDir
    $env:PATH = "$dotnetDir;$env:PATH"
}

function Install-Wix {
    $wix = Get-WixInfo
    if ($wix) { return }
    $dotnet = Get-CommandPath 'dotnet.exe'
    if (-not $dotnet) { throw 'WiX ставится как dotnet tool, но .NET SDK не найден' }
    Write-Host '  dotnet tool install --global wix'
    Invoke-NativeStream -FilePath $dotnet -Arguments @('tool', 'install', '--global', 'wix')
    if ($LASTEXITCODE -ne 0) { throw "dotnet tool install wix завершился с кодом $LASTEXITCODE" }
    $dotnetTools = Join-Path $env:USERPROFILE '.dotnet\tools'
    if (Test-Path -LiteralPath $dotnetTools) {
        Add-UserPathEntry $dotnetTools
        $env:PATH = "$dotnetTools;$env:PATH"
    }
}

function Install-Jdk {
    New-Item -ItemType Directory -Force -Path $jdkRoot | Out-Null
    $url = 'https://api.adoptium.net/v3/binary/latest/21/ga/windows/x64/jdk/hotspot/normal/eclipse?project=jdk'
    $zip = Join-Path $env:TEMP 'temurin21-jdk.zip'
    Invoke-Download $url $zip
    $extract = Join-Path $env:TEMP ('jdk-extract-' + [guid]::NewGuid().ToString('N'))
    Expand-Archive -LiteralPath $zip -DestinationPath $extract -Force
    $homeDir = Get-ChildItem -LiteralPath $extract -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin\java.exe') } | Select-Object -First 1
    if (-not $homeDir) { throw 'В архиве JDK не найден каталог с bin\java.exe' }
    $target = Join-Path $jdkRoot $homeDir.Name
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    Move-Item -LiteralPath $homeDir.FullName -Destination $target
    $current = Join-Path $jdkRoot 'current'
    if (Test-Path -LiteralPath $current) {
        try {
            [IO.Directory]::Delete($current, $false)
        } catch {
            Remove-Item -LiteralPath $current -Recurse -Force
        }
    }
    New-Item -ItemType Junction -Path $current -Target $target | Out-Null
    Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
}

function Get-CommandLineToolsUrl {
    $repositoryUrl = 'https://dl.google.com/android/repository/repository2-3.xml'
    $xmlText = (Invoke-WebRequest -Uri $repositoryUrl -UseBasicParsing -TimeoutSec 120).Content
    $matches = [regex]::Matches($xmlText, 'commandlinetools-win-(\d+)_latest\.zip')
    if ($matches.Count -eq 0) { throw 'Не найден commandlinetools-win в repository2-3.xml' }
    $latest = $matches | Sort-Object { [int]$_.Groups[1].Value } | Select-Object -Last 1
    return "https://dl.google.com/android/repository/$($latest.Value)"
}

function Install-AndroidCmdlineTools {
    param([string]$SdkPath = $androidSdkDir)
    New-Item -ItemType Directory -Force -Path $SdkPath | Out-Null
    $sdkmanager = Join-Path $SdkPath 'cmdline-tools\latest\bin\sdkmanager.bat'
    if (-not (Test-Path -LiteralPath $sdkmanager)) {
        $url = Get-CommandLineToolsUrl
        $zip = Join-Path $env:TEMP 'commandlinetools-win.zip'
        Invoke-Download $url $zip
        $extract = Join-Path $env:TEMP ('cmdline-tools-' + [guid]::NewGuid().ToString('N'))
        Expand-Archive -LiteralPath $zip -DestinationPath $extract -Force
        $source = Join-Path $extract 'cmdline-tools'
        if (-not (Test-Path -LiteralPath $source)) { throw 'В архиве cmdline-tools нет каталога cmdline-tools' }
        $destinationRoot = Join-Path $SdkPath 'cmdline-tools'
        New-Item -ItemType Directory -Force -Path $destinationRoot | Out-Null
        $destination = Join-Path $destinationRoot 'latest'
        if (Test-Path -LiteralPath $destination) { Remove-Item -LiteralPath $destination -Recurse -Force }
        Move-Item -LiteralPath $source -Destination $destination
        Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
    }
}

function Install-AndroidSdkPackages {
    param([string]$SdkPath = $androidSdkDir)
    $sdkmanager = Join-Path $SdkPath 'cmdline-tools\latest\bin\sdkmanager.bat'
    if (-not (Test-Path -LiteralPath $sdkmanager)) { throw "Не найден $sdkmanager" }
    $jdk = Find-Jdk
    if (-not $jdk) { throw 'Для sdkmanager нужен JDK 21' }
    $env:JAVA_HOME = $jdk.Path
    $env:PATH = "$($jdk.Path)\bin;$env:PATH"

    $packages = @(
        'platform-tools',
        "platforms;android-$compileSdk.0",
        "build-tools;$compileSdk.0.0"
    )
    $answers = ((1..100 | ForEach-Object { 'y' }) -join "`r`n")
    Write-Host "  sdkmanager: $($packages -join ', ')"
    Invoke-NativeStream -FilePath $sdkmanager -Arguments (@("--sdk_root=$SdkPath") + $packages) -InputText $answers
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "sdkmanager не установил все пакеты (код $LASTEXITCODE), пробую минимум"
        Invoke-NativeStream -FilePath $sdkmanager -Arguments @("--sdk_root=$SdkPath", 'platform-tools', "platforms;android-$compileSdk.0") -InputText $answers
    }
    Write-Host '  sdkmanager --licenses'
    Invoke-NativeStream -FilePath $sdkmanager -Arguments @("--sdk_root=$SdkPath", '--licenses') -InputText $answers
}

function Enable-LongPaths {
    if (-not $isAdmin) { return }
    try {
        $current = (Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' -Name 'LongPathsEnabled' -ErrorAction SilentlyContinue).LongPathsEnabled
        if ($current -ne 1) {
            Set-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' -Name 'LongPathsEnabled' -Value 1 -Type DWord
            Write-Host '  Включена поддержка длинных путей (LongPathsEnabled=1)'
        }
    } catch {
        Write-Warning "Не удалось включить длинные пути: $($_.Exception.Message)"
    }
}

# ---------------------------------------------------------------------------
# Основной сценарий
# ---------------------------------------------------------------------------

Write-Host "Tremotesf: проверка окружения сборки"
Write-Host "  пользователь: $($identity.Name)"
Write-Host "  администратор: $isAdmin"
Write-Host "  проект: $repoRoot"
Write-Host "  лог: $LogPath"
if ($script:wingetVersion) {
    Write-Host "  winget: $script:wingetVersion"
} else {
    Write-Host "  winget: недоступен (будут использоваться прямые загрузки)"
}
Write-Host ''

Invoke-Checks
$missing = Write-Report

if (-not $Install) {
    if ($missing -gt 0) {
        Write-Host ''
        Write-Host 'Запустите с -Install, чтобы доустановить недостающее:'
        Write-Host '  powershell -NoProfile -ExecutionPolicy Bypass -File .\setup-build-env.ps1 -Install'
        exit 1
    }
    exit 0
}

if ($missing -eq 0) {
    Write-Host ''
    Set-DetectedEnvironment
    Write-Host 'Устанавливать нечего.'
    exit 0
}

Write-Host ''
Write-Host '================ Установка ================'
if (-not $isAdmin) {
    Write-Warning 'Скрипт запущен без прав администратора (-NoElevate): Visual Studio, CMake и .NET SDK установить не получится.'
}

try {
    Enable-LongPaths

    if ($needDesktop) {
        $git = Get-GitPath
        if (-not $git) {
            Write-Host '[Git]'
            Install-Git
            Update-ProcessPath
        }

        $vs = Get-VsInstallation
        if (-not $vs) {
            Write-Host '[Visual Studio + MSVC] (долго: 15-40 минут)'
            Install-VisualStudio
            Update-ProcessPath
        }

        $cmake = Get-CMakeInfo
        if (-not $cmake -or -not (Test-VersionAtLeast $cmake.Version $minCmakeVersion)) {
            Write-Host '[CMake]'
            Install-CMake
            Update-ProcessPath
        }

        if (-not (Get-NinjaPath)) {
            Write-Host '[Ninja]'
            Install-Ninja
            Update-ProcessPath
        }

        if (-not (Get-VcpkgInfo)) {
            Write-Host '[vcpkg]'
            Install-Vcpkg
            Set-UserEnvironmentVariable 'VCPKG_ROOT' $vcpkgDir
        } else {
            $vcpkg = Get-VcpkgInfo
            Set-UserEnvironmentVariable 'VCPKG_ROOT' $vcpkg.Path
        }
    }

    if ($needAndroid) {
        $jdk = Find-Jdk
        if (-not $jdk) {
            Write-Host '[JDK 21]'
            Install-Jdk
            $jdk = Find-Jdk
            if (-not $jdk) { throw 'JDK 21 не установился' }
        }
        Set-UserEnvironmentVariable 'JAVA_HOME' $jdk.Path
        Add-UserPathEntry (Join-Path $jdk.Path 'bin')

        $sdk = Find-AndroidSdk
        if (-not $sdk) {
            Write-Host '[Android SDK]'
            Install-AndroidCmdlineTools -SdkPath $androidSdkDir
            $sdk = Get-AndroidSdkInfo $androidSdkDir
        } elseif (-not $sdk.HasCmdlineTools) {
            Write-Host '[Android SDK: cmdline-tools]'
            Install-AndroidCmdlineTools -SdkPath $sdk.Path
            $sdk = Get-AndroidSdkInfo $sdk.Path
        }

        if ($sdk) {
            $platformOk = $false
            foreach ($platform in $sdk.Platforms) {
                if ($platform -match "^android-$requiredPlatformSuffix(\.\d+)?$") { $platformOk = $true }
            }
            if (-not $platformOk -or -not $sdk.HasPlatformTools -or $sdk.BuildTools.Count -eq 0) {
                Write-Host '[Android SDK: пакеты]'
                Install-AndroidSdkPackages -SdkPath $sdk.Path
                $sdk = Get-AndroidSdkInfo $sdk.Path
            }
            Set-UserEnvironmentVariable 'ANDROID_HOME' $sdk.Path
            Set-UserEnvironmentVariable 'ANDROID_SDK_ROOT' $sdk.Path
            Add-UserPathEntry (Join-Path $sdk.Path 'platform-tools')
            Add-UserPathEntry (Join-Path $sdk.Path 'cmdline-tools\latest\bin')
        }
    }

    if ($needDesktop) {
        $sdkVersions = Get-DotnetSdkVersions
        $dotnetOk = $false
        foreach ($version in $sdkVersions) {
            if ([int]($version.Split('.')[0]) -ge $minDotnetMajor) { $dotnetOk = $true }
        }
        if (-not $dotnetOk) {
            Write-Host '[.NET SDK]'
            Install-DotnetSdk
            Update-ProcessPath
        }
        if (-not (Get-WixInfo)) {
            Write-Host '[WiX]'
            Install-Wix
        }
    }
} catch {
    Write-Error $_
    Write-Host ''
    Write-Host 'Установка прервана. Исправьте ошибку и запустите скрипт снова — он продолжит с недостающих компонентов.'
    exit 1
}

Write-Host ''
Write-Host 'Повторная проверка после установки:'
Update-ProcessPath
Set-DetectedEnvironment
Invoke-Checks
$missing = Write-Report

if ($missing -eq 0) {
    Write-Host ''
    Write-Host 'Готово. Дальше:'
    Write-Host '  .\build-windows.ps1      # desktop (dev)'
    Write-Host '  .\build-android.ps1      # Android Google debug'
    Write-Host '  .\build-installer.ps1    # MSI'
    exit 0
}

Write-Host ''
Write-Host 'Часть компонентов всё ещё отсутствует. Проверьте лог и сообщения выше.'
exit 1
