# SPDX-License-Identifier: MIT
function Get-PolicyPython {
  $paths = @(foreach ($directory in $env:Path.Split(';')) {
    if ($directory) { [IO.Path]::Combine($directory.Trim('"'), 'python.exe') }
  })
  foreach ($key in 'HKCU:\Software\Python\PythonCore\*\InstallPath','HKLM:\Software\Python\PythonCore\*\InstallPath') {
    foreach ($install in Get-ItemProperty $key -ErrorAction SilentlyContinue) {
      if ($install.ExecutablePath) { $paths += $install.ExecutablePath }
      elseif ($install.'(default)') { $paths += Join-Path $install.'(default)' 'python.exe' }
    }
  }
  foreach ($path in $paths | Select-Object -Unique) {
    if ($path -and [IO.File]::Exists($path) -and $path -notlike '*\WindowsApps\*') {
      try {
        & $path -I -B -c 'import sys; sys.exit(sys.version_info < (3, 11))'
        if ($LASTEXITCODE -eq 0) { return $path }
      } catch [System.Management.Automation.ApplicationFailedException] {
        continue
      }
    }
  }
  throw 'The registry requires an executable Python 3.11 or later. Put a working python.exe on PATH and retry.'
}
