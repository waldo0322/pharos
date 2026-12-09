# SPDX-License-Identifier: MIT
# PHAROS run bundle: a self-contained folder in the deployed layout of spec CH02 2.10.9, made from a build tree of
# tools\build\build.ps1. The executables find their root from their own location (the parent of bin\, CH10 10.1.2),
# so the folder runs anywhere, also away from the repository.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File <repo>\tools\build\bundle.ps1 -Tag all -Preset win-release -Out <folder>
#     -Tag      build tree out\build\_units\<Tag>\<Preset> (made by build.ps1 with the same -Tag and -Preset)
#     -Preset   win-release (default), win-ci, win-debug
#     -BuildDir use this staged build directory in place of -Tag and -Preset
#     -Out      the bundle folder (absolute, or relative to the current folder); it must not exist or be empty
#     -Force    replace an existing non-empty -Out folder
#     -GuiSelfTest  also copy pharos_gui_engine.exe for the hidden-window test in bundle_check.ps1
#
# Content: bin\ (pharos.exe by default), the data folders the build staged into its deployment root (registry, presets, scenarios,
# campaigns, schemas, tests\vectors and, where the tree has them, tests\oracle, tests\golden and tests\scenarios),
# an empty gui\ and a three-line README.txt. The GUI fonts and string tables are inside the
# executables (CH02 2.10.10), so the GUI needs no other file. Out\ (run results) and the files in gui\ are made on the
# first run. Checks before it ends: the staged data equal the tree's files (a warning names the differences), and no
# executable holds the repository path or the user profile path (UTF-8 or UTF-16, either separator).
[CmdletBinding(DefaultParameterSetName = 'Tag')]
param(
  [Parameter(Mandatory = $true, ParameterSetName = 'Tag')][string]$Tag,
  [Parameter(ParameterSetName = 'Tag')][string]$Preset = 'win-release',
  [Parameter(Mandatory = $true, ParameterSetName = 'BuildDir')][string]$BuildDir,
  [Parameter(Mandatory = $true)][string]$Out,
  [switch]$Force,
  [switch]$GuiSelfTest
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = if ($PSCmdlet.ParameterSetName -eq 'BuildDir') { (Resolve-Path -LiteralPath $BuildDir).Path }
         else { Join-Path $repo "out\build\_units\$Tag\$Preset" }
$bin = Join-Path $build 'bin'
if (-not (Test-Path -LiteralPath (Join-Path $bin 'pharos.exe'))) { throw "no pharos.exe in $bin (build first)" }

if ([System.IO.Path]::IsPathRooted($Out)) { $dest = $Out } else { $dest = Join-Path (Get-Location).Path $Out }
$dest = [System.IO.Path]::GetFullPath($dest)
if (Test-Path -LiteralPath $dest) {
  if (@(Get-ChildItem -LiteralPath $dest -Force).Count -gt 0) {
    if (-not $Force) { throw "$dest exists and is not empty (use -Force to replace it)" }
    Remove-Item -LiteralPath $dest -Recurse -Force
  }
}
New-Item -ItemType Directory -Force -Path (Join-Path $dest 'bin') | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $dest 'LICENSES') | Out-Null
foreach ($notice in @('LICENSE', 'THIRD_PARTY_NOTICES', 'LICENSES/CC-BY-4.0.txt')) {
  Copy-Item -LiteralPath (Join-Path $repo $notice) -Destination (Join-Path $dest $notice)
}

# Executables.
$exes = @('pharos.exe')
if ($GuiSelfTest) { $exes += 'pharos_gui_engine.exe' }
foreach ($e in $exes) {
  $src = Join-Path $bin $e
  Copy-Item -LiteralPath $src -Destination (Join-Path $dest "bin\$e")
}

# Data folders, as sim_stage copied them into the build folder (CH02 2.10.2); the bundle holds what this build used.
$folders = @('registry', 'presets', 'scenarios', 'campaigns', 'schemas', 'tests\vectors', 'tests\oracle',
             'tests\golden', 'tests\scenarios')
$required = @('registry', 'presets', 'scenarios', 'campaigns', 'schemas')
$differ = @()
foreach ($f in $folders) {
  $staged = Join-Path $build $f
  if (-not (Test-Path -LiteralPath $staged)) {
    if ($required -contains $f) { throw "the build folder has no staged $f (target sim_stage)" }
    continue
  }
  $target = Join-Path $dest $f
  New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent) | Out-Null
  Copy-Item -LiteralPath $staged -Destination $target -Recurse
  # The tree's files now: a file changed, added or removed since the build is reported, not copied.
  $tree = Join-Path $repo $f
  $a = @{}
  foreach ($x in Get-ChildItem -LiteralPath $target -Recurse -File) {
    $a[$x.FullName.Substring($target.Length)] = (Get-FileHash -LiteralPath $x.FullName -Algorithm SHA256).Hash
  }
  if (Test-Path -LiteralPath $tree) {
    foreach ($x in Get-ChildItem -LiteralPath $tree -Recurse -File) {
      $rel = $x.FullName.Substring($tree.Length)
      if (-not $a.ContainsKey($rel)) { $differ += "$f$rel (in the tree, not in the build)"; continue }
      if ($a[$rel] -ne (Get-FileHash -LiteralPath $x.FullName -Algorithm SHA256).Hash) { $differ += "$f$rel (changed)" }
      $a.Remove($rel)
    }
  }
  foreach ($rel in $a.Keys) { $differ += "$f$rel (in the build, not in the tree)" }
}
New-Item -ItemType Directory -Force -Path (Join-Path $dest 'gui') | Out-Null

# No executable may hold an absolute path of the build machine.
$latin1 = [System.Text.Encoding]::GetEncoding(28591)
$patterns = @()
foreach ($p in @($repo, $env:USERPROFILE)) {
  if (-not $p) { continue }
  foreach ($q in @($p.Replace('/', '\'), $p.Replace('\', '/'))) {
    $patterns += $latin1.GetString([System.Text.Encoding]::UTF8.GetBytes($q))
    $patterns += $latin1.GetString([System.Text.Encoding]::Unicode.GetBytes($q))
  }
}
foreach ($x in Get-ChildItem -LiteralPath (Join-Path $dest 'bin') -File) {
  $text = $latin1.GetString([System.IO.File]::ReadAllBytes($x.FullName))
  foreach ($pat in $patterns) {
    if ($text.IndexOf($pat, [System.StringComparison]::OrdinalIgnoreCase) -ge 0) {
      throw "$($x.Name) holds a path of the build machine; a product executable must find its root from its location"
    }
  }
}

# README.txt: three lines, from the executable's own --version.
$version = @{}
foreach ($line in (& (Join-Path $dest 'bin\pharos.exe') --version)) {
  $i = $line.IndexOf('=')
  if ($i -gt 0) { $version[$line.Substring(0, $i)] = $line.Substring($i + 1) }
}
if ($LASTEXITCODE -ne 0) { throw "bin\pharos.exe --version failed ($LASTEXITCODE)" }
$commit = $version['tool.code.commit']
if (-not $commit) { throw 'bin\pharos.exe --version gave no tool.code.commit' }
$release = $version['tool.code.tag']
if (-not $release) { $release = 'untagged' }
$ident = "commit $($commit.Substring(0, 12))"
if ($version['tool.code.dirty'] -eq 'true') { $ident += ' (uncommitted changes)' }
$readme = @(
  "PHAROS $release, $ident, $($version['build.config']) build for Windows x64, bundled $(Get-Date -Format yyyy-MM-dd).",
  'GUI: start bin\pharos.exe without arguments (double-click it); runs are written to out\ and window settings to gui\.',
  'Command line: bin\pharos.exe --run scenarios\scn_blair_t1.toml --out out\run1 (bin\pharos.exe --help lists the commands).'
)
[System.IO.File]::WriteAllText((Join-Path $dest 'README.txt'), (($readme -join "`r`n") + "`r`n"), [System.Text.Encoding]::ASCII)

$files = @(Get-ChildItem -LiteralPath $dest -Recurse -File)
$bytes = ($files | Measure-Object -Property Length -Sum).Sum
foreach ($d in $differ) { Write-Warning "the tree differs from the build: $d" }
Write-Host ("OK  bundle: {0} ({1} files, {2:N1} MB, {3})" -f $dest, $files.Count, ($bytes / 1MB), $ident)
