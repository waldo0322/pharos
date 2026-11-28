# SPDX-License-Identifier: MIT
# Check that a run bundle of tools\build\bundle.ps1 works away from the repository. The bundle is copied to a new
# folder under %TEMP%; there it runs
#   bin\pharos.exe --validate scenarios\scn_blair_t1.toml       exit 0, the cell line, "summary cells=1 errors=0"
#   bin\pharos.exe --run scenarios\scn_blair_t1.toml --out out\check
#                                                             exit 0, DONE "status=OK", result_hash (= -ExpectHash...)
#   bin\pharos.exe --verify            (working folder C:\)   exit 0, the registry copy of the bundle equals the
#                                                             embedded registry (EQ-02-001): the root comes from the
#                                                             executable's location, not from the working folder
#   bin\pharos_gui_engine.exe --self-test out\gui_selftest      with a -GuiSelfTest bundle: hidden-window GUI run
#                                                             against --run (REQ-ARC-011); exit 0, "RESULT PASS"
#   bin\pharos.exe (no argument, only with -OpenWindow)          the GUI window opens (minimized) on the copy, writes
#                                                             gui\session.toml there, is closed, exit 0
# and the copy is removed (unless -Keep). Every output line is printed. Exit code 0 when every check passes, else 1.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File <repo>\tools\build\bundle_check.ps1 -Bundle <folder> [-ExpectHash <hex>] [-OpenWindow] [-Keep]
param(
  [Parameter(Mandatory = $true)][string]$Bundle,
  [string]$ExpectHash = '',
  [switch]$OpenWindow,
  [switch]$Keep
)
$ErrorActionPreference = 'Stop'
$src = (Resolve-Path -LiteralPath $Bundle).Path
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('pharos_bundle_check_' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
Copy-Item -LiteralPath $src -Destination $tmp -Recurse
Write-Host "copy: $tmp"
$failures = 0

function Invoke-Step([string]$title, [string]$exe, [string[]]$arguments, [string]$cwd) {
  $o = Join-Path $tmp ('step_' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
  $p = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $cwd -NoNewWindow -Wait -PassThru `
         -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err"
  $out = @(Get-Content -LiteralPath "$o.out" -Encoding UTF8)
  $err = @(Get-Content -LiteralPath "$o.err" -Encoding UTF8)
  Remove-Item -LiteralPath "$o.out", "$o.err" -Force
  Write-Host "> $title (exit $($p.ExitCode))"
  foreach ($l in $out) { Write-Host "  $l" }
  foreach ($l in $err) { Write-Host "  [stderr] $l" }
  return [pscustomobject]@{ Code = $p.ExitCode; Out = $out; Err = $err }
}

function Check([bool]$ok, [string]$what) {
  if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failures++ }
}

try {
  $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
  $notices = @('LICENSE', 'THIRD_PARTY_NOTICES')
  if (Test-Path -LiteralPath (Join-Path $repo 'docs/LICENSE') -PathType Leaf) {
    $notices += 'docs/LICENSE'
  }
  foreach ($notice in $notices) {
    $copy = Join-Path $tmp $notice
    $matches = (Test-Path -LiteralPath $copy -PathType Leaf) -and
      ((Get-FileHash -LiteralPath $copy).Hash -eq (Get-FileHash -LiteralPath (Join-Path $repo $notice)).Hash)
    Check $matches "$notice matches the source file"
  }
  $pharos = Join-Path $tmp 'bin\pharos.exe'
  $v = Invoke-Step 'bin\pharos.exe --validate scenarios\scn_blair_t1.toml' $pharos @('--validate', 'scenarios\scn_blair_t1.toml') $tmp
  Check ($v.Code -eq 0 -and $v.Out.Count -ge 2 -and $v.Out[0].StartsWith('cell=- config_hash=') -and
         $v.Out[-1].StartsWith('summary cells=1 errors=0 ')) '--validate: exit 0, cell line, no error'

  $r = Invoke-Step 'bin\pharos.exe --run scenarios\scn_blair_t1.toml --out out\check' $pharos @('--run', 'scenarios\scn_blair_t1.toml', '--out', 'out\check') $tmp
  $done = @(Get-ChildItem -LiteralPath (Join-Path $tmp 'out\check\SCN-BLAIR-T1') -Directory -ErrorAction SilentlyContinue |
            ForEach-Object { Join-Path $_.FullName 'DONE' } | Where-Object { Test-Path -LiteralPath $_ })
  $lines = @()
  if ($done.Count -eq 1) { $lines = @(Get-Content -LiteralPath $done[0]) }
  foreach ($l in $lines) { Write-Host "  DONE: $l" }
  $hashOk = $lines.Count -eq 3 -and $lines[1].StartsWith('result_hash=') -and $lines[1].Length -eq 76
  if ($ExpectHash) { $hashOk = $hashOk -and $lines[1].StartsWith("result_hash=$ExpectHash") }
  Check ($r.Code -eq 0 -and $done.Count -eq 1 -and $lines.Count -eq 3 -and $lines[0] -eq 'status=OK' -and $hashOk) `
        "--run: exit 0, one run folder, DONE status=OK, result_hash$(if ($ExpectHash) { " starts with $ExpectHash" })"

  $s = Invoke-Step 'bin\pharos.exe --verify (working folder: the system drive root)' $pharos @('--verify') "$env:SystemDrive\"
  Check ($s.Code -eq 0 -and ($s.Out -match '^PASS EQ-02-001 registry').Count -eq 1 -and $s.Out[-1] -match ' fail=0 ') `
        '--verify smoke from another working folder: exit 0, the registry copy equals the embedded registry'

  $gui = Join-Path $tmp 'bin\pharos_gui_engine.exe'
  if (Test-Path -LiteralPath $gui) {
    $g = Invoke-Step 'bin\pharos_gui_engine.exe --self-test out\gui_selftest' $gui @('--self-test', 'out\gui_selftest') $tmp
    Check ($g.Code -eq 0 -and ($g.Out -contains 'RESULT PASS')) 'GUI self-test on the engine (hidden window): exit 0, RESULT PASS'
  } else {
    Write-Host 'no bin\pharos_gui_engine.exe: the GUI self-test did not run'
  }

  if ($OpenWindow) {
    # pharos.exe without arguments: the window opens minimized, writes <copy>\gui\session.toml on its first run
    # (CH13 13.1.5, 13.6.2), is closed like a user closes it, and ends with exit code 0.
    Write-Host '> bin\pharos.exe without arguments (window minimized, closed after it wrote gui\session.toml)'
    $session = Join-Path $tmp 'gui\session.toml'
    $w = Start-Process -FilePath $pharos -WorkingDirectory $tmp -WindowStyle Minimized -PassThru
    $seen = $false
    for ($i = 0; $i -lt 60 -and -not $w.HasExited; $i++) {
      Start-Sleep -Milliseconds 500
      $w.Refresh()
      if ((Test-Path -LiteralPath $session) -and $w.MainWindowHandle -ne [IntPtr]::Zero) { $seen = $true; break }
    }
    $title = $w.MainWindowTitle
    Start-Sleep -Seconds 2   # a few frames on the engine services
    $alive = -not $w.HasExited
    if ($alive) { [void]$w.CloseMainWindow() }
    if (-not $w.WaitForExit(30000)) { $w.Kill(); $w.WaitForExit() }
    Write-Host "  window title [$title], session.toml written: $seen, running after 2 s: $alive, exit $($w.ExitCode)"
    Check ($seen -and $alive -and $title -eq 'PHAROS' -and $w.ExitCode -eq 0) `
          'pharos.exe without arguments: the PHAROS window opened on the copy (gui\session.toml there), closed, exit 0'
  }
} finally {
  if ($Keep) {
    Write-Host "kept: $tmp"
  } else {
    for ($i = 0; $i -lt 20 -and (Test-Path -LiteralPath $tmp); $i++) {
      try { Remove-Item -LiteralPath $tmp -Recurse -Force } catch { Start-Sleep -Milliseconds 250 }
    }
    if (Test-Path -LiteralPath $tmp) { Write-Host "FAIL the copy could not be removed: $tmp"; $failures++ }
    else { Write-Host "removed: $tmp" }
  }
}
if ($failures -eq 0) { Write-Host 'OK  bundle check: every check passed'; exit 0 }
Write-Host "bundle check: $failures check(s) failed"
exit 1
