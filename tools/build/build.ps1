# SPDX-License-Identifier: MIT
# PHAROS unit build. Follows the procedure of spec CH02 2.10.4 (configure from an ASCII
# current directory, paths passed as arguments). Each caller builds in its own tree,
# <tree>\out\build\_units\<Tag>\<Preset>, so that concurrent builds do not collide.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File <repo>\tools\build\build.ps1 -Units "base;num" -Tag num
#     -Units      units in dependency order; defaults to tools/build/units.txt
#     -Tag        name of your private build tree
#     -Preset     win-release (default), win-debug, win-ci (warnings as errors)
#     -Target     build only this target (default: everything configured)
#     -NoTest     skip ctest
#     -TestRegex  run only ctest tests matching this regular expression
#     -Fresh      wipe the build tree first
#     -Jobs       parallel compile jobs (default 4)
#     -Define     CMake cache options for the configure step, comma-separated: "NAME=VALUE,NAME2=VALUE2"
param(
  [string]$Units,
  [Parameter(Mandatory = $true)][string]$Tag,
  [string]$Preset = 'win-release',
  [string]$Target = '',
  [switch]$NoTest,
  [string]$TestRegex = '',
  [switch]$Fresh,
  [int]$Jobs = 4,
  [string]$Define = '',
  [switch]$Incremental
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $Units) { $Units = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'units.txt')) -join ';' }
$bin = Join-Path $repo "out\build\_units\$Tag\$Preset"
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'C++ compiler shell missing. Complete the Toolchain setup in tools/build/README.md and retry.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No x64 C++ toolchain found. Complete the Toolchain setup in tools/build/README.md and retry.' }
$env:Path = (Split-Path $vswhere) + ';' + $env:Path
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
if ($Define -notmatch 'PILOT_CATCH2_PREFIX') {
  $catch2 = Join-Path $repo 'out\_deps\catch2\lib\cmake\Catch2\Catch2ConfigVersion.cmake'
  if (-not (Test-Path -LiteralPath $catch2)) {
    throw 'Catch2 is missing from out\_deps\catch2. Complete "Catch2 (once per clone)" in tools/build/README.md and retry.'
  }
  if (Select-String -LiteralPath $catch2 -SimpleMatch '"4" STREQUAL ""' -Quiet) {
    throw ('out\_deps\catch2 holds a 32-bit Catch2. Remove out\_deps\catch2 and out\_deps\_catch2_build. ' +
           'Repeat "Catch2 (once per clone)" in tools/build/README.md from an x64 developer PowerShell for VS 2022.')
  }
}

if ($Fresh) {
  # A file-sync or antivirus client may hold a folder of the old build tree for a moment.
  for ($i = 0; $i -lt 10 -and (Test-Path -LiteralPath $bin); $i++) {
    try { Remove-Item -LiteralPath $bin -Recurse -Force -ErrorAction Stop } catch { Start-Sleep -Seconds 3 }
  }
  if (Test-Path -LiteralPath $bin) { throw "-Fresh: the build tree $bin could not be removed" }
}
Push-Location "$env:SystemDrive\"
try {
  $defs = @($Define -split ',' | Where-Object { $_ } | ForEach-Object { "-D$_" })
  $cachedUnits = "PILOT_UNITS:STRING=$Units"
  $reuse = $false
  $oldPrefix = $null
  if ((Test-Path -LiteralPath "$bin\build.ninja") -and (Test-Path -LiteralPath "$bin\CMakeCache.txt")) {
    $cache = [IO.File]::ReadAllLines("$bin\CMakeCache.txt")
    $oldPrefix = $cache | Where-Object { $_ -match '^PHAROS_CL_INCLUDE_PREFIX:[^=]+=' } | Select-Object -First 1
    if ($oldPrefix) { $oldPrefix = $oldPrefix.Substring($oldPrefix.IndexOf('=') + 1) } else { $oldPrefix = '' }
    if ($cache -notcontains ('CMAKE_HOME_DIRECTORY:INTERNAL=' + $repo.Replace('\','/')) -or
        $cache -notcontains ('CMAKE_CACHEFILE_DIR:INTERNAL=' + $bin.Replace('\','/'))) {
      throw 'This build tree belongs to another path. Choose a new -Tag x_... in this copy.'
    }
    $reuse = $Incremental -and $oldPrefix -and -not $Define -and ($cache -ccontains $cachedUnits)
  }
  # Ninja uses a UTF-8 build file. Probe cl directly because CMake versions
  # which decode /showIncludes through the OEM code page can mangle its prefix.
  $probeDir = Join-Path $bin 'CMakeFiles/include-prefix'
  [IO.Directory]::CreateDirectory($probeDir) | Out-Null
  [IO.File]::WriteAllText((Join-Path $probeDir 'pharos_probe.h'), '')
  [IO.File]::WriteAllText((Join-Path $probeDir 'probe.cpp'), '#include "pharos_probe.h"')
  $probe = New-Object Diagnostics.ProcessStartInfo
  $probe.FileName = (Get-Command cl.exe).Source
  $probe.WorkingDirectory = $probeDir
  $probe.Arguments = '/nologo /Zs /showIncludes probe.cpp'
  $probe.UseShellExecute = $false
  $probe.RedirectStandardOutput = $true
  $probe.CreateNoWindow = $true
  $process = [Diagnostics.Process]::Start($probe)
  $stream = New-Object IO.MemoryStream
  $process.StandardOutput.BaseStream.CopyTo($stream)
  $process.WaitForExit()
  if ($process.ExitCode) { throw 'Cannot probe the MSVC include prefix.' }
  $bytes = $stream.ToArray()
  try { $output = (New-Object Text.UTF8Encoding($false,$true)).GetString($bytes) }
  catch { $output = [Text.Encoding]::Default.GetString($bytes) }
  if ($output -notmatch '(?m)^([^\r\n]+?:\s+)(?:[A-Za-z]:[\\/]|\\\\)[^\r\n]*pharos_probe\.h') {
    throw "Cannot identify the MSVC include prefix in $output"
  }
  $prefix = $Matches[1].TrimEnd()
  if (-not $reuse -or $oldPrefix -cne $prefix) {
    if ($null -ne $oldPrefix -and $oldPrefix -cne $prefix) {
      # Previous objects may have no header dependencies. Rebuild them once to populate Ninja's database.
      & cmake --build $bin --target clean
      if ($LASTEXITCODE -ne 0) { throw "include dependency rebuild failed ($LASTEXITCODE)" }
    }
    & cmake -S $repo --preset $Preset -B $bin "-DPILOT_UNITS=$Units" "-DPHAROS_CL_INCLUDE_PREFIX=$prefix" @defs
    if ($LASTEXITCODE -ne 0) { throw "configure failed ($LASTEXITCODE)" }
  }
  if ($Target) { & cmake --build $bin --parallel $Jobs --target $Target } else { & cmake --build $bin --parallel $Jobs }
  if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
  if (-not $NoTest) {
    if ($TestRegex) { & ctest --test-dir $bin --output-on-failure -R $TestRegex }
    else { & ctest --test-dir $bin --output-on-failure }
    if ($LASTEXITCODE -ne 0) { throw "tests failed ($LASTEXITCODE)" }
  }
  Write-Host "OK  build tree: $bin"
} finally {
  Pop-Location
}
