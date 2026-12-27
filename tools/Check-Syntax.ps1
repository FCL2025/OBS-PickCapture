<#
.SYNOPSIS
    對單一或多個 .cpp 做編譯檢查（只編譯、不連結），不會動到共用的 build 目錄。

.DESCRIPTION
    平行開發時，跑完整 cmake build 會被其他人正在編輯的檔案干擾。
    這個腳本只針對指定的檔案跑 cl /c，把 .obj 丟到各自的暫存目錄，
    因此多個人可以同時使用而不互相影響。

.EXAMPLE
    tools\Check-Syntax.ps1 src\win\geometry.cpp src\win\corners.cpp
#>
[CmdletBinding()]
param(
    # Position = 0 一定要寫：ValueFromRemainingArguments 本身不會吃第一個位置參數，
    # 少了它第一個檔名會被綁到後面的具名參數上。
    [Parameter(Mandatory, Position = 0, ValueFromRemainingArguments)]
    [string[]] $Files
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars  = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "找不到 vcvars64.bat：$vcvars" }

$includes = @(
    (Join-Path $repoRoot 'src'),
    (Join-Path $repoRoot 'third_party\obs-src\libobs'),
    (Join-Path $repoRoot 'third_party\obs-src\frontend\api'),
    (Join-Path $repoRoot 'third_party\qt6\include'),
    (Join-Path $repoRoot 'third_party\qt6\include\QtCore'),
    (Join-Path $repoRoot 'third_party\qt6\include\QtGui'),
    (Join-Path $repoRoot 'third_party\qt6\include\QtWidgets'),
    (Join-Path $repoRoot 'build\obs-generated'),
    (Join-Path $repoRoot 'build\generated')
)

foreach ($inc in $includes) {
    if (-not (Test-Path $inc)) {
        throw "缺少 include 目錄 $inc —— 請先跑一次 tools\Build.ps1 產生 build 目錄。"
    }
}

# 我們自己的 src 用 /I，libobs 等第三方標頭用 /external:I 以壓掉它們的警告
$incArgs = "/I`"$($includes[0])`" " + (($includes[1..($includes.Count - 1)] | ForEach-Object { "/external:I`"$_`"" }) -join ' ')
$defs    = '/DWIN32_LEAN_AND_MEAN /DNOMINMAX /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS'
$flags   = "/nologo /c /EHsc /std:c++17 /W4 /permissive- /Zc:__cplusplus /utf-8 /Zs /external:W0"

$failed = @()
foreach ($file in $Files) {
    $full = if ([System.IO.Path]::IsPathRooted($file)) { $file } else { Join-Path $repoRoot $file }
    if (-not (Test-Path $full)) { throw "找不到檔案：$full" }

    Write-Host "檢查 $file" -ForegroundColor Cyan
    $cmd = "call `"$vcvars`" >nul && cl $flags $defs $incArgs `"$full`""
    $out = & cmd.exe /c $cmd 2>&1
    if ($LASTEXITCODE -ne 0) {
        $failed += $file
        $out | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    } else {
        $out | Where-Object { $_ -match 'warning' } | ForEach-Object { Write-Host "  $_" -ForegroundColor Yellow }
        Write-Host "  OK" -ForegroundColor Green
    }
}

if ($failed.Count -gt 0) {
    Write-Host ""
    Write-Host "編譯失敗：$($failed -join ', ')" -ForegroundColor Red
    exit 1
}
Write-Host ""
Write-Host "全部通過。" -ForegroundColor Green
