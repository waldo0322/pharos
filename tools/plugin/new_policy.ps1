# SPDX-License-Identifier: MIT

<#
.SYNOPSIS
Create an external policy and its registration test, or remove one by name.
.PARAMETER Name
Use 1-32 lower-case letters, digits and single internal underscores, starting with a letter.
The names x and ext_x both create src/plugins/ext_x.
.PARAMETER Policies
Create or remove the policy in one folder outside the PHAROS checkout.
.PARAMETER Id
Defaults to ALG-EXT-<NAME>-v1. An explicit extension ID also determines the alg.* configuration prefix.
.PARAMETER From
The default example supplies class-weight dispatch when L2 is selected. Use template to start with empty hooks.
.PARAMETER Layers
Select separate layer interfaces. The default example owns L2. The empty template owns all three by default.
The host requires one L1 owner. Without L1, try_policy retains a compatible baseline owner or adds ALG-EDF-v1.
Unowned L2 uses host dispatch. L3 is optional.
.PARAMETER Roles
Select the unified IPolicy interface. Pass one or more distinct roles as an array or a comma list.
The generated hooks share one PolicyContext. Use either -Roles or -Layers.
.EXAMPLE
./new_policy.ps1 -Name demo -From template -Layers L1,L3
.EXAMPLE
./new_policy.ps1 -Name demo2 -Roles L1,L3
#>
[CmdletBinding(DefaultParameterSetName='Add')]
param(
  [Parameter(Mandatory,ParameterSetName='Add')][string]$Name,
  [Parameter(ParameterSetName='Add')][string]$Id,
  [Parameter(ParameterSetName='Add')][ValidateSet('example','template')][string]$From = 'example',
  [Parameter(ParameterSetName='Add')][string[]]$Layers,
  [Parameter(ParameterSetName='Add')][string[]]$Roles,
  [Parameter(Mandatory,ParameterSetName='Remove')][string]$Remove,
  [ValidateNotNullOrEmpty()][string]$Policies
)
$ErrorActionPreference = 'Stop'
try {
  . (Join-Path $PSScriptRoot 'policy_python.ps1')
  $python = Get-PolicyPython
  $arguments = @('add', $Name, '--from', $From)
  if ($Id) { $arguments += @('--id', $Id) }
  if ($PSBoundParameters.ContainsKey('Layers')) { $arguments += "--layers=$($Layers -join ',')" }
  if ($PSBoundParameters.ContainsKey('Roles')) { $arguments += "--roles=$($Roles -join ',')" }
  if ($PSCmdlet.ParameterSetName -eq 'Remove') { $arguments = @('remove', $Remove) }
  $root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..')).ToUpperInvariant()
  if ($Policies) {
    $arguments += @('--policies', $Policies)
    $root = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Policies).ToUpperInvariant()
  }
  $hash = [Security.Cryptography.SHA256]::Create()
  try { $key = [BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::UTF8.GetBytes($root))) }
  finally { $hash.Dispose() }
  $mutex = New-Object Threading.Mutex($false, "Local\PolicyFiles-$key")
  try {
    try { $null = $mutex.WaitOne() } catch [Threading.AbandonedMutexException] {}
    try {
      & $python -I -B (Join-Path $PSScriptRoot 'new_policy.py') @arguments
      $result = $LASTEXITCODE
    } finally { $mutex.ReleaseMutex() }
  } finally { $mutex.Dispose() }
  exit $result
} catch {
  [Console]::Error.WriteLine($_.Exception.Message)
  exit 1
}
