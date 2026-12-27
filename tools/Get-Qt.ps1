<#
.SYNOPSIS
    取得與 OBS 同版本的 Qt 6 開發檔（標頭與匯入函式庫）。

.DESCRIPTION
    來源工具列上的視窗下拉選單是 Qt 元件，建置時需要 Qt 標頭；執行時用的是
    OBS 自己帶的 Qt DLL，所以不需要另外散布任何 Qt 檔案。

    版本與 SHA256 直接讀 obs-studio 原始碼裡的 CMakePresets.json，
    這樣拿到的一定跟該版 OBS 官方建置用的是同一包。

.EXAMPLE
    tools\Get-Qt.ps1
#>
[CmdletBinding()]
param(
    [string] $ObsSrc,
    [string] $OutDir
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $ObsSrc) { $ObsSrc = Join-Path $repoRoot 'third_party\obs-src' }
if (-not $OutDir) { $OutDir = Join-Path $repoRoot 'third_party\qt6' }

$presets = Get-Content (Join-Path $ObsSrc 'CMakePresets.json') -Raw | ConvertFrom-Json
$deps = $presets.configurePresets | Where-Object { $_.name -eq 'dependencies' }
$qt = $deps.vendor.'obsproject.com/obs-studio'.dependencies.qt6
$version = $qt.version
$expected = $qt.hashes.'windows-x64'

$stamp = Join-Path $OutDir 'qt-deps-version.txt'
if ((Test-Path $stamp) -and (Get-Content $stamp -Raw).Trim() -eq $version) {
    Write-Host "Qt 開發檔已是 $version"
    return
}

$url = "$($qt.baseUrl)/$version/windows-deps-qt6-$version-x64.zip"
$zip = Join-Path ([System.IO.Path]::GetTempPath()) "pickcapture-qt6-$version.zip"

Write-Host "下載 $url"
$previousProgress = $ProgressPreference
$ProgressPreference = 'SilentlyContinue' # 進度列會讓 PowerShell 5.1 的下載慢上數十倍
try {
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
} finally { $ProgressPreference = $previousProgress }

$actual = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
if ($actual -ne $expected) {
    Remove-Item -Force $zip
    throw "Qt 開發檔的 SHA256 不符（預期 $expected，實際 $actual）"
}

if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force $OutDir | Out-Null
Expand-Archive -Path $zip -DestinationPath $OutDir
Remove-Item -Force $zip

# 最後才寫版本戳記，中途失敗的話下次會重來
Set-Content -Path $stamp -Value $version -Encoding ascii -NoNewline
Write-Host "Qt 開發檔 $version 已就緒： $OutDir" -ForegroundColor Green
