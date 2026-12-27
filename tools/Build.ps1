<#
.SYNOPSIS
    設定並建置 obs-pickcapture，建置後自動部署到使用者的 OBS 外掛目錄。

.EXAMPLE
    tools\Build.ps1
    tools\Build.ps1 -Config Debug
    tools\Build.ps1 -BuildDir build-mine -NoDeploy
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')]
    [string] $Config = 'RelWithDebInfo',

    [string] $BuildDir = 'build',

    [switch] $NoDeploy,

    [switch] $Clean
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildPath = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $repoRoot $BuildDir }

function Find-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -property installationPath
        $candidate = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path $candidate) { return $candidate }
    }
    throw "找不到 cmake.exe。請安裝 CMake，或安裝 Visual Studio 的『C++ CMake 工具』元件。"
}

$cmake = Find-CMake
Write-Host "cmake: $cmake"

# OBS SDK 前置條件
$obsLibs = 'obs.lib', 'obs-frontend-api.lib' | ForEach-Object { Join-Path $repoRoot "third_party\obs-lib\$_" }
if ($obsLibs | Where-Object { -not (Test-Path $_) }) {
    Write-Host "找不到 OBS 匯入函式庫，先產生…" -ForegroundColor Yellow
    & (Join-Path $PSScriptRoot 'Make-ObsLib.ps1')
}

$obsHeaders = Join-Path $repoRoot 'third_party\obs-src\libobs\obs-module.h'
if (-not (Test-Path $obsHeaders)) {
    $version = Get-Content (Join-Path $repoRoot 'third_party\obs-lib\obs-version.txt') -ErrorAction SilentlyContinue
    if (-not $version) { $version = '32.2.2' }
    Write-Host "找不到 libobs 標頭，從 obs-studio $version 取得…" -ForegroundColor Yellow
    $src = Join-Path $repoRoot 'third_party\obs-src'
    & git clone --filter=blob:none --no-checkout --depth 1 --branch $version https://github.com/obsproject/obs-studio $src
    Push-Location $src
    try {
        & git sparse-checkout set libobs frontend/api
        & git checkout
    } finally { Pop-Location }
}

# 舊的 checkout 只取了 libobs，補上 OBS 主視窗的 API 標頭
if (-not (Test-Path (Join-Path $repoRoot 'third_party\obs-src\frontend\api\obs-frontend-api.h'))) {
    & git -C (Join-Path $repoRoot 'third_party\obs-src') sparse-checkout add frontend/api
}

& (Join-Path $PSScriptRoot 'Get-Qt.ps1')

# 語系檔的佔位符若與英文版不符，log 的格式字串在執行期就會讀錯參數，
# 所以在建置前先擋下來。
& (Join-Path $PSScriptRoot 'Check-Locale.ps1')
if ($LASTEXITCODE -ne 0) { throw "語系檔檢查未通過" }

# OBS 執行中時會鎖住已載入的 DLL，複製會失敗且錯誤訊息很難懂。
if (-not $NoDeploy -and (Get-Process obs64 -ErrorAction SilentlyContinue)) {
    throw "OBS Studio 正在執行，無法覆蓋已載入的外掛 DLL。請先關閉 OBS，或加上 -NoDeploy 只建置不部署。"
}

if ($Clean -and (Test-Path $buildPath)) {
    Write-Host "清除 $buildPath" -ForegroundColor Yellow
    Remove-Item -Recurse -Force $buildPath
}

$deploy = if ($NoDeploy) { 'OFF' } else { 'ON' }

& $cmake -S $repoRoot -B $buildPath -G "Visual Studio 18 2026" -A x64 "-DDEPLOY_TO_OBS=$deploy"
if ($LASTEXITCODE -ne 0) { throw "cmake 設定失敗" }

& $cmake --build $buildPath --config $Config
if ($LASTEXITCODE -ne 0) { throw "建置失敗" }

Write-Host ""
Write-Host "建置完成： $buildPath\$Config\obs-pickcapture.dll" -ForegroundColor Green
if (-not $NoDeploy) {
    Write-Host "已部署到： $env:PROGRAMDATA\obs-studio\plugins\obs-pickcapture" -ForegroundColor Green
}
