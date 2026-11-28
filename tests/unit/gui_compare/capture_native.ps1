# SPDX-License-Identifier: MIT
# Capture this harness's two native folder pickers and its private Explorer destination.
param(
  [Parameter(Mandatory=$true)][string]$Executable,
  [Parameter(Mandatory=$true)][string]$OutputDirectory,
  [int]$Width = 1280, [int]$Height = 760
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
if (-not ('CompareNativeCapture' -as [type])) {
  Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class CompareNativeCapture {
  [StructLayout(LayoutKind.Sequential)] public struct Bounds { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out Bounds bounds);
  public delegate bool WindowCallback(IntPtr hwnd, IntPtr state);
  [DllImport("user32.dll")] static extern bool EnumWindows(WindowCallback callback, IntPtr state);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr hwnd, StringBuilder title, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int n);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
  public static IntPtr FindPicker(uint pid, string expected) {
    IntPtr result=IntPtr.Zero;
    EnumWindows(delegate(IntPtr h, IntPtr unused) {
      uint actual; GetWindowThreadProcessId(h,out actual);
      if(actual!=pid) return true;
      var name=new StringBuilder(64); GetClassName(h,name,name.Capacity);
      var title=new StringBuilder(256); GetWindowText(h,title,title.Capacity);
      if(name.ToString()!="#32770" || title.ToString()!=expected) return true;
      result=h; return false;
    },IntPtr.Zero);
    return result;
  }
}
'@
}
function Save-NativeWindow([IntPtr]$WindowHandle,[string]$File) {
  $dpi = [CompareNativeCapture]::SetThreadDpiAwarenessContext([IntPtr](-4))
  if (![CompareNativeCapture]::SetWindowPos($WindowHandle,[IntPtr]::Zero,0,0,$Width,$Height,86)) { throw 'Cannot size the capture window.' }
  Start-Sleep -Milliseconds 2200
  $bounds = New-Object CompareNativeCapture+Bounds
  if (![CompareNativeCapture]::GetWindowRect($WindowHandle,[ref]$bounds)) { throw 'Cannot measure native window.' }
  $actualWidth = $bounds.Right - $bounds.Left
  $actualHeight = $bounds.Bottom - $bounds.Top
  $bitmap = New-Object System.Drawing.Bitmap($actualWidth,$actualHeight,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
  $graphics = [Drawing.Graphics]::FromImage($bitmap)
  try {
    $dc = $graphics.GetHdc()
    try { $printed = [CompareNativeCapture]::PrintWindow($WindowHandle,$dc,2) }
    finally { $graphics.ReleaseHdc($dc) }
    if (!$printed) { throw 'Windows did not render the target window.' }
    $sample = $bitmap.GetPixel(2,2).ToArgb()
    $painted = $false
    for ($y = 12; $y -lt $Height -and !$painted; $y += 13) {
      for ($x = 12; $x -lt $Width; $x += 13) {
        if ($bitmap.GetPixel($x,$y).ToArgb() -ne $sample) { $painted = $true; break }
      }
    }
    if (!$painted) { throw 'Windows returned a blank screenshot for the owned window.' }
    $output = New-Object System.Drawing.Bitmap($Width,$Height,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $page = [Drawing.Graphics]::FromImage($output)
    try {
      $ratio = [Math]::Min($Width / $actualWidth, $Height / $actualHeight)
      $w = [int]($actualWidth * $ratio)
      $h = [int]($actualHeight * $ratio)
      $page.DrawImage($bitmap,[int](($Width-$w)/2),[int](($Height-$h)/2),$w,$h)
      $output.Save($File,[Drawing.Imaging.ImageFormat]::Png)
    } finally { $page.Dispose(); $output.Dispose() }
  } finally { $graphics.Dispose(); $bitmap.Dispose(); [void][CompareNativeCapture]::SetThreadDpiAwarenessContext($dpi) }
}
$folder = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)).FullName
$prefix = Join-Path $folder 'compare'
$program = (Resolve-Path -LiteralPath $Executable).Path
$shell = New-Object -ComObject Shell.Application
$previous = @($shell.Windows() | ForEach-Object { $_.HWND })
$marker = $prefix + '_explorer_path.txt'
$started = [DateTime]::UtcNow
$process = Start-Process -FilePath $program -ArgumentList @(('"{0}"' -f $prefix),$Width,$Height,'--native') -WindowStyle Hidden -PassThru
try {
  foreach ($side in 'Baseline A','Candidate B') {
    $deadline = [DateTime]::UtcNow.AddSeconds(35)
    $title = "Choose a completed run folder for $side"
    do {
      $dialog = [CompareNativeCapture]::FindPicker($process.Id,$title)
      if ($dialog -ne [IntPtr]::Zero) { break }
      if ($process.HasExited) { throw "Picker was not opened: $title." }
      Start-Sleep -Milliseconds 125
    } while ([DateTime]::UtcNow -lt $deadline)
    if ($dialog -eq [IntPtr]::Zero) { throw "No owned picker with title $title." }
    $ending = if ($side -eq 'Baseline A') { 'native_picker_a' } else { 'native_picker_b' }
    try { Save-NativeWindow $dialog ($prefix + '_' + $ending + '.png') }
    finally {
      if ([CompareNativeCapture]::FindPicker($process.Id,$title) -eq $dialog) {
        [void][CompareNativeCapture]::PostMessage($dialog,16,[IntPtr]::Zero,[IntPtr]::Zero)
      }
    }
  }
  $deadline = [DateTime]::UtcNow.AddSeconds(45)
  do {
    if ((Test-Path -LiteralPath $marker) -and (Get-Item -LiteralPath $marker).LastWriteTimeUtc -ge $started) {
      $expected = [IO.File]::ReadAllText($marker)
      if ((Split-Path -Leaf $expected) -ne 'R2_D_native_explorer') { throw 'Unexpected native proof folder.' }
      foreach ($window in @($shell.Windows())) {
        try { $shown = $window.Document.Folder.Self.Path } catch { continue }
        if ($shown -ne $expected -or $previous -contains $window.HWND) { continue }
        try { Save-NativeWindow ([IntPtr]$window.HWND) ($prefix + '_native_explorer.png') }
        finally { $window.Quit() }
        if (!$process.WaitForExit(10000) -or $process.ExitCode -ne 0) { throw 'Native harness failed.' }
        return
      }
    }
    Start-Sleep -Milliseconds 200
  } while ([DateTime]::UtcNow -lt $deadline)
  throw 'Explorer did not show the private fixture.'
} finally {
  if (!$process.HasExited) { $process.Kill(); $process.WaitForExit() }
  $process.Dispose()
}
