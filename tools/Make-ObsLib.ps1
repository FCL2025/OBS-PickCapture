<#
.SYNOPSIS
    從已安裝的 OBS Studio 產生匯入函式庫 (obs.lib)，讓外掛不必自行建置整個 obs-studio。

.DESCRIPTION
    OBS 的安裝檔沒有附 SDK，但 obs.dll 匯出了完整的 libobs C API。
    本腳本用 dumpbin 讀出匯出表、產生 .def，再用 lib.exe 產生 x64 匯入函式庫。

    這是「本機快速路徑」。若要做可重現的發佈建置，請改用官方 buildspec 流程。

.PARAMETER ObsBin
    OBS 的 64 位元執行檔目錄，預設 C:\Program Files\obs-studio\bin\64bit

.PARAMETER OutDir
    產出目錄，預設 <repo>\third_party\obs-lib

.PARAMETER Dlls
    要處理的 DLL 名稱（不含副檔名），預設 obs（libobs）與 obs-frontend-api（OBS 主視窗的 API）
#>
[CmdletBinding()]
param(
    [string]   $ObsBin = 'C:\Program Files\obs-studio\bin\64bit',
    [string]   $OutDir,
    [string[]] $Dlls   = @('obs', 'obs-frontend-api')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $OutDir) { $OutDir = Join-Path $repoRoot 'third_party\obs-lib' }

function Find-MsvcTool {
    param([Parameter(Mandatory)][string] $Name)

    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        throw "找不到 $Name，也找不到 vswhere.exe。請在 'x64 Native Tools Command Prompt' 中執行，或安裝 Visual Studio C++ 工作負載。"
    }

    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw "vswhere 找不到含 MSVC 工具鏈的 Visual Studio 安裝。" }

    $toolsRoot = Join-Path $vsPath 'VC\Tools\MSVC'
    $latest = Get-ChildItem $toolsRoot -Directory |
              Sort-Object { [version] $_.Name } -Descending |
              Select-Object -First 1
    if (-not $latest) { throw "在 $toolsRoot 下找不到任何 MSVC 工具鏈版本。" }

    $tool = Join-Path $latest.FullName "bin\Hostx64\x64\$Name"
    if (-not (Test-Path $tool)) { throw "找不到 $tool" }
    return $tool
}

$dumpbin = Find-MsvcTool 'dumpbin.exe'
$libExe  = Find-MsvcTool 'lib.exe'
Write-Host "dumpbin : $dumpbin"
Write-Host "lib     : $libExe"

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

foreach ($name in $Dlls) {
    $dll = Join-Path $ObsBin "$name.dll"
    if (-not (Test-Path $dll)) { throw "找不到 $dll —— 請用 -ObsBin 指定正確的 OBS bin\64bit 目錄。" }

    $version = (Get-Item $dll).VersionInfo.ProductVersion
    Write-Host ""
    Write-Host "處理 $name.dll (OBS $version)" -ForegroundColor Cyan

    $exports = & $dumpbin /nologo /exports $dll

    # dumpbin 匯出表的資料列格式： <ordinal> <hint> <RVA> <symbol>
    # 轉送 (forwarded) 的項目沒有 RVA，格式為： <ordinal> <hint> <symbol> = <target>
    $symbols = [System.Collections.Generic.List[string]]::new()
    foreach ($line in $exports) {
        if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]{8}\s+(\S+)') {
            $symbols.Add($Matches[1])
        }
        elseif ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+(\S+)\s+=\s+\S+') {
            $symbols.Add($Matches[1])
        }
    }

    if ($symbols.Count -eq 0) { throw "從 $dll 解析不到任何匯出符號，dumpbin 輸出格式可能有變。" }
    Write-Host "  匯出符號： $($symbols.Count)"

    $def = Join-Path $OutDir "$name.def"
    $sb  = [System.Text.StringBuilder]::new()
    [void] $sb.AppendLine("LIBRARY $name")
    [void] $sb.AppendLine('EXPORTS')
    foreach ($s in ($symbols | Sort-Object -Unique)) { [void] $sb.AppendLine("    $s") }
    [System.IO.File]::WriteAllText($def, $sb.ToString(), [System.Text.UTF8Encoding]::new($false))

    $lib = Join-Path $OutDir "$name.lib"
    & $libExe /nologo "/def:$def" /machine:x64 "/out:$lib" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "lib.exe 產生 $lib 失敗 (exit $LASTEXITCODE)" }

    Write-Host "  產出： $lib" -ForegroundColor Green
}

# 記下來源 OBS 版本，建置時用來提醒版本不符
$stamp = Join-Path $OutDir 'obs-version.txt'
(Get-Item (Join-Path $ObsBin 'obs64.exe')).VersionInfo.ProductVersion.Trim() |
    Set-Content -Path $stamp -Encoding ascii -NoNewline

Write-Host ""
Write-Host "完成。OBS 版本 $(Get-Content $stamp) 已記錄於 $stamp" -ForegroundColor Green
