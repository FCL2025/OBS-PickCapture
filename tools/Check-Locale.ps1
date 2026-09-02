<#
.SYNOPSIS
    檢查各語系檔的鍵是否齊全，以及 printf 佔位符是否與英文版一致。

.DESCRIPTION
    log 訊息的格式字串是從語系檔讀進來的，所以翻譯如果少寫、多寫或調換了
    %s / %d / %lu / %.1f，執行期就會讀到錯誤的參數 —— 這是未定義行為。
    這個腳本把那類錯誤在建置前就擋下來。

    以 en-US.ini 為基準，檢查每個語系檔：
      1. 有沒有缺少的鍵（缺少的會 fallback 到英文，只是警告）
      2. 有沒有多出來的鍵（多半是打錯字，警告）
      3. 佔位符的種類與順序是否完全一致（不一致就是錯誤）

.EXAMPLE
    tools\Check-Locale.ps1
#>
[CmdletBinding()]
param(
    [string] $LocaleDir
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $LocaleDir) { $LocaleDir = Join-Path $repoRoot 'data\locale' }

function Read-LocaleFile {
    param([Parameter(Mandatory)][string] $Path)

    $entries = [ordered] @{}
    foreach ($line in [System.IO.File]::ReadAllLines($Path, [System.Text.UTF8Encoding]::new($false))) {
        $trimmed = $line.Trim()
        if ($trimmed -eq '' -or $trimmed.StartsWith('#')) { continue }

        if ($trimmed -match '^([A-Za-z0-9_.]+)\s*=\s*"(.*)"$') {
            $entries[$Matches[1]] = $Matches[2]
        } else {
            Write-Warning "$([System.IO.Path]::GetFileName($Path)): 無法解析的行： $trimmed"
        }
    }
    return $entries
}

# printf 轉換規格。%% 是跳脫，不算佔位符。
$specPattern = '%(?:%|[-+ #0]*[0-9*]*(?:\.[0-9*]+)?(?:hh|h|ll|l|L|z|j|t)?[diouxXeEfgGaAcsp])'

function Get-Placeholders {
    param([Parameter(Mandatory)][AllowEmptyString()][string] $Text)

    $found = @()
    foreach ($m in [regex]::Matches($Text, $specPattern)) {
        if ($m.Value -ne '%%') { $found += $m.Value }
    }
    return , $found
}

$reference = Join-Path $LocaleDir 'en-US.ini'
if (-not (Test-Path $reference)) { throw "找不到基準語系檔 $reference" }

$base = Read-LocaleFile $reference
Write-Host "基準： en-US.ini（$($base.Count) 個鍵）" -ForegroundColor Cyan

$errors = 0
$warnings = 0

foreach ($file in Get-ChildItem $LocaleDir -Filter '*.ini' | Sort-Object Name) {
    if ($file.Name -eq 'en-US.ini') { continue }

    Write-Host ""
    Write-Host "檢查 $($file.Name)" -ForegroundColor Cyan

    # 語系檔一定要是 UTF-8 無 BOM，OBS 才讀得對
    $head = [System.IO.File]::ReadAllBytes($file.FullName) | Select-Object -First 3
    if ($head.Count -ge 3 -and $head[0] -eq 0xEF -and $head[1] -eq 0xBB -and $head[2] -eq 0xBF) {
        Write-Host "  [錯誤] 檔案有 UTF-8 BOM，OBS 會把第一個鍵讀壞" -ForegroundColor Red
        $errors++
    }

    $entries = Read-LocaleFile $file.FullName

    foreach ($key in $base.Keys) {
        if (-not $entries.Contains($key)) {
            Write-Host "  [警告] 缺少鍵（會 fallback 到英文）： $key" -ForegroundColor Yellow
            $warnings++
            continue
        }

        $expected = Get-Placeholders $base[$key]
        $actual = Get-Placeholders $entries[$key]

        if (($expected -join ' ') -ne ($actual -join ' ')) {
            Write-Host "  [錯誤] 佔位符不一致： $key" -ForegroundColor Red
            Write-Host "         en-US : $($expected -join ' ')" -ForegroundColor Red
            Write-Host "         此檔案: $($actual -join ' ')" -ForegroundColor Red
            $errors++
        }
    }

    foreach ($key in $entries.Keys) {
        if (-not $base.Contains($key)) {
            Write-Host "  [警告] en-US.ini 裡沒有這個鍵（打錯字？）： $key" -ForegroundColor Yellow
            $warnings++
        }
    }

    if ($errors -eq 0) {
        Write-Host "  $($entries.Count) 個鍵，佔位符全部相符" -ForegroundColor Green
    }
}

Write-Host ""
if ($errors -gt 0) {
    Write-Host "有 $errors 個錯誤、$warnings 個警告。" -ForegroundColor Red
    exit 1
}
Write-Host "全部通過（$warnings 個警告）。" -ForegroundColor Green
