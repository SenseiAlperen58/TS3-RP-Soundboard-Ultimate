<#
.SYNOPSIS
  Build, install, package and verify the plugin. One entry point, used both by
  CI (.github/workflows/ci.yml) and by hand on a dev machine, so the two can
  never check different things.

.DESCRIPTION
  Stages:
    configure -> build -> install -> [package] -> verify

  The verify stage runs three independent checks:
    1. scripts/check-imports.ps1   - the loader must not import a runtime DLL
                                     that the TeamSpeak client could shadow.
    2. rpsu_plugin_check.exe       - LoadLibrary + GetProcAddress + apiVersion,
                                     exactly what the TS3 client does.
    3. scripts/check-package.js    - package contents and metadata.

  What this does NOT cover: it never launches TeamSpeak, so it cannot prove
  behaviour inside the client. For that, run scripts/test-teamspeak.ps1 on a
  machine that has TeamSpeak installed.

.EXAMPLE
  pwsh -File scripts/verify.ps1
  pwsh -File scripts/verify.ps1 -Package
  pwsh -File scripts/verify.ps1 -SkipBuild -BuildDir build
#>
[CmdletBinding()]
param(
  [string]$BuildDir = 'build',
  [string]$Generator = '',
  [string]$Config = 'Release',
  [switch]$Package,
  [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$global:LASTEXITCODE = 0

# pwsh (PowerShell 7) is not installed everywhere; Windows PowerShell runs these
# scripts fine.
$powershell = if (Get-Command pwsh -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell' }

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildPath = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $repoRoot $BuildDir }
$installPath = Join-Path $buildPath 'install'

function Invoke-Step {
  param([string]$Name, [scriptblock]$Body)

  Write-Host ''
  Write-Host "=== $Name ===" -ForegroundColor Cyan
  & $Body
  if ($LASTEXITCODE -ne 0) {
    throw "$Name failed with exit code $LASTEXITCODE"
  }
}

if (-not $SkipBuild) {
  $configureArgs = @('-S', $repoRoot, '-B', $buildPath, "-DCMAKE_BUILD_TYPE=$Config")
  if ($Generator) { $configureArgs += @('-G', $Generator) }
  if ($Package) { $configureArgs += '-DRPSU_MAKE_PLUGIN_FILE=ON' }

  Invoke-Step 'configure' { cmake @configureArgs }
  Invoke-Step 'build' { cmake --build $buildPath --config $Config }
  Invoke-Step 'install' { cmake --install $buildPath --config $Config --prefix $installPath }
}

if (-not (Test-Path $installPath)) {
  throw "install prefix not found: $installPath (run without -SkipBuild first)"
}

Invoke-Step 'verify: loader imports' {
  & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check-imports.ps1') -InstallPrefix $installPath
}

Invoke-Step 'verify: simulated TeamSpeak load' {
  $checker = Get-ChildItem -Path $buildPath -Filter 'rpsu_plugin_check.exe' -Recurse -File |
    Select-Object -First 1
  if (-not $checker) {
    Write-Host 'rpsu_plugin_check.exe was not built' -ForegroundColor Red
    $global:LASTEXITCODE = 1
    return
  }
  & $checker.FullName $installPath
}

Invoke-Step 'verify: package contents' {
  & node (Join-Path $PSScriptRoot 'check-package.js') $installPath
}

Invoke-Step 'verify: repo metadata' {
  & npm --prefix $repoRoot test
}

Invoke-Step 'verify: release metadata' {
  & node (Join-Path $repoRoot 'scripts/validate-release.js')
}

Write-Host ''
Write-Host 'verify: OK' -ForegroundColor Green
