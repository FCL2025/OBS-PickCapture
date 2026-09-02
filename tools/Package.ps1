<#
.SYNOPSIS
    打包成可直接解壓到 OBS 外掛目錄的 zip，用於 GitHub Release。

.DESCRIPTION
    產出的壓縮檔內含一層 obs-pickcapture\ 目錄，使用者只要把它整個解壓到
    %PROGRAMDATA%\obs-studio\plugins\ 底下就完成安裝。

.EXAMPLE
    tools\Package.ps1
    tools\Package.ps1 -SkipBuild
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')]
    [string] $Config = 'RelWithDebInfo',

    [string] $BuildDir = 'build',

    [string] $OutDir = 'dist',

    # 已經建置過就不用再跑一次（例如剛用 Build.ps1 部署完）
    [switch] $SkipBuild
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildPath = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $repoRoot $BuildDir }
$outPath = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $repoRoot $OutDir }

# 版本號以 CMakeLists.txt 為唯一來源，避免多處手動同步
$cmakeText = Get-Content (Join-Path $repoRoot 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\(obs-pickcapture\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    throw "無法從 CMakeLists.txt 讀出版本號"
}
$version = $Matches[1]
Write-Host "版本： $version"

if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'Build.ps1') -Config $Config -BuildDir $BuildDir -NoDeploy
    if ($LASTEXITCODE -ne 0) { throw "建置失敗" }
}

$dll = Join-Path $buildPath "$Config\obs-pickcapture.dll"
if (-not (Test-Path $dll)) { throw "找不到 $dll，請先建置。" }

# 乾淨的暫存目錄，避免把上一次的殘留檔案打包進去
$stage = Join-Path $outPath 'stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
$root = Join-Path $stage 'obs-pickcapture'
New-Item -ItemType Directory -Force (Join-Path $root 'bin\64bit') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $root 'data') | Out-Null

Copy-Item $dll (Join-Path $root 'bin\64bit')
Copy-Item (Join-Path $repoRoot 'data\*') (Join-Path $root 'data') -Recurse
Copy-Item (Join-Path $repoRoot 'README.md') $root
Copy-Item (Join-Path $repoRoot 'README.en.md') $root

$zip = Join-Path $outPath "obs-pickcapture-$version-windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $root -DestinationPath $zip -CompressionLevel Optimal
Remove-Item -Recurse -Force $stage

$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()

Write-Host ""
Write-Host "打包完成： $zip" -ForegroundColor Green
Write-Host "SHA256:   $hash"
