<#
.SYNOPSIS
  Fails if the TeamSpeak-facing loader DLL depends on anything TeamSpeak might
  not be able to resolve.

.DESCRIPTION
  rp_soundboard_ultimate_win64.dll is the only file the TeamSpeak client calls
  LoadLibrary() on. If any DLL it imports cannot be resolved, the client aborts
  the load and reports "Failed to open plugin." together with an uninitialised
  api-version number - without ever calling ts3plugin_apiVersion().

  The TeamSpeak install directory wins the Windows DLL search order and ships
  its own copy of several Microsoft runtime DLLs. Those get replaced whenever
  the client updates, so a loader linked against the dynamic CRT can start
  failing after a TeamSpeak update with no change on our side. The loader
  therefore links the CRT statically (CMakeLists.txt, MSVC_RUNTIME_LIBRARY) and
  this script is what stops that from silently regressing.

  The runtime .bin is only reported, not enforced: it legitimately imports Qt
  and the CRT, and both are shipped next to it.

.PARAMETER InstallPrefix
  Directory containing package.ini and plugins/ (a `cmake --install` prefix).
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)]
  [string]$InstallPrefix
)

$ErrorActionPreference = 'Stop'

# DLLs the loader must never import. Expressed as a denylist rather than an
# allowlist on purpose: a new MSVC version may legitimately add a system import
# (bcrypt, ole32, ...), and a denylist does not turn that into a false alarm.
$forbidden = @(
  '^vcruntime',      # /MD C runtime
  '^msvcp',          # /MD C++ runtime
  '^msvcr',          # pre-2015 CRT
  '^ucrtbase',       # universal CRT
  '^api-ms-win-crt', # universal CRT apisets
  '^qt\d',           # Qt belongs to the runtime .bin only
  '^lib(stdc\+\+|gcc|winpthread)'  # MinGW runtime
)

function Get-Dependents {
  param([string]$Path)

  $dumpbin = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
  if ($dumpbin) {
    $raw = & $dumpbin.Source /nologo /dependents $Path
    if ($LASTEXITCODE -ne 0) { throw "dumpbin failed on $Path" }
    $inList = $false
    $names = New-Object System.Collections.Generic.List[string]
    foreach ($line in $raw) {
      if ($line -match 'Image has the following dependencies') { $inList = $true; continue }
      if ($inList) {
        if ($line -match 'Summary') { break }
        $t = $line.Trim()
        if ($t -match '^[\w\.\-\+]+\.dll$') { $names.Add($t) }
      }
    }
    return $names
  }

  # Fallback for machines without the MSVC toolchain on PATH: parse the PE
  # import directory directly. Slower, but keeps the check runnable anywhere.
  return Get-PeImports -Path $Path
}

function Get-PeImports {
  param([string]$Path)

  $bytes = [System.IO.File]::ReadAllBytes($Path)
  $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
  if ([BitConverter]::ToUInt32($bytes, $peOff) -ne 0x00004550) { throw "not a PE file: $Path" }

  $numberOfSections = [BitConverter]::ToUInt16($bytes, $peOff + 6)
  $optHeaderOff = $peOff + 24
  $magic = [BitConverter]::ToUInt16($bytes, $optHeaderOff)
  $isPe32Plus = ($magic -eq 0x20B)
  $dataDirOff = $optHeaderOff + $(if ($isPe32Plus) { 112 } else { 96 })
  $importRva = [BitConverter]::ToUInt32($bytes, $dataDirOff + 8)   # directory 1 = imports
  if ($importRva -eq 0) { return @() }

  $sections = @()
  $secOff = $optHeaderOff + [BitConverter]::ToUInt16($bytes, $peOff + 20)
  for ($i = 0; $i -lt $numberOfSections; $i++) {
    $s = $secOff + ($i * 40)
    $sections += [pscustomobject]@{
      VirtualAddress = [BitConverter]::ToUInt32($bytes, $s + 12)
      VirtualSize    = [BitConverter]::ToUInt32($bytes, $s + 8)
      RawPointer     = [BitConverter]::ToUInt32($bytes, $s + 20)
    }
  }

  function Convert-RvaToOffset([uint32]$rva) {
    foreach ($s in $sections) {
      if ($rva -ge $s.VirtualAddress -and $rva -lt ($s.VirtualAddress + [Math]::Max($s.VirtualSize, 1))) {
        return $s.RawPointer + ($rva - $s.VirtualAddress)
      }
    }
    return 0
  }

  $names = New-Object System.Collections.Generic.List[string]
  $entry = Convert-RvaToOffset $importRva
  while ($entry -gt 0) {
    $nameRva = [BitConverter]::ToUInt32($bytes, $entry + 12)
    if ($nameRva -eq 0) { break }
    $nameOff = Convert-RvaToOffset $nameRva
    if ($nameOff -eq 0) { break }
    $end = $nameOff
    while ($bytes[$end] -ne 0) { $end++ }
    $names.Add([Text.Encoding]::ASCII.GetString($bytes, $nameOff, $end - $nameOff))
    $entry += 20
  }
  return $names
}

$loader = Join-Path $InstallPrefix 'plugins\rp_soundboard_ultimate_win64.dll'
$runtime = Join-Path $InstallPrefix 'plugins\rp_soundboard_ultimate\rp_soundboard_ultimate_runtime.bin'

if (-not (Test-Path $loader)) { throw "loader not found: $loader" }

Write-Host "check-imports: loader $loader"
$loaderImports = @(Get-Dependents -Path $loader)
if ($loaderImports.Count -eq 0) { throw "could not read the import table of $loader" }

$violations = @()
$clean = @()
foreach ($dll in $loaderImports) {
  $lower = $dll.ToLowerInvariant()
  $hit = $forbidden | Where-Object { $lower -match $_ }
  if ($hit) {
    $violations += $dll
    Write-Host "  [FAIL] imports $dll"
  } else {
    $clean += $dll
  }
}

# A healthy loader imports a handful of system DLLs; only list them when the
# list is short enough to be worth reading.
if ($clean.Count -le 12) {
  foreach ($dll in $clean) { Write-Host "  [ ok ] imports $dll" }
} else {
  Write-Host "  [ ok ] $($clean.Count) permitted system imports"
}

if ($violations.Count -gt 0) {
  Write-Host ''
  Write-Host 'check-imports: FAILED'
  Write-Host '  The loader imports a runtime DLL that the TeamSpeak client may replace'
  Write-Host '  or shadow. When the client ships an incompatible copy, LoadLibrary fails'
  Write-Host '  and TeamSpeak shows "Failed to open plugin.".'
  Write-Host '  Fix: keep MSVC_RUNTIME_LIBRARY on the loader target set to MultiThreaded'
  Write-Host '  (static CRT) in CMakeLists.txt, and keep Qt out of src/plugin_loader.c.'
  exit 1
}

if (Test-Path $runtime) {
  Write-Host ''
  Write-Host "check-imports: runtime $runtime (informational)"
  foreach ($dll in @(Get-Dependents -Path $runtime)) {
    Write-Host "  - $dll"
  }
}

Write-Host ''
Write-Host 'check-imports: OK'

exit 0
