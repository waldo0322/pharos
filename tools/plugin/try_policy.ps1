# SPDX-License-Identifier: MIT

<#
.SYNOPSIS
Build a local policy and compare it with a baseline. Use its name with or without ext_.
.DESCRIPTION
Replace the baseline plug-ins that own any of the selected policy's roles. If the resulting
selection lacks L1, the candidate uses ALG-EDF-v1. The comparison reports each arm's selection.
.PARAMETER Policies
Policy folders outside the PHAROS checkout, separated by semicolons.
#>
param(
  [Parameter(Mandatory)][string]$Name,
  [string[]]$Baseline = @('ALG-EDF-v1'),
  [string]$Scenario = '',
  [int]$Runs = 1,
  [string]$Tag = 'x_try_policy',
  [int]$Jobs = 3,
  [string]$Policies
)
$ErrorActionPreference = 'Stop'
try {
  . (Join-Path $PSScriptRoot 'policy_python.ps1')
  $python = Get-PolicyPython
  $arguments = @('--name', $Name, '--runs', $Runs, '--tag', $Tag, '--jobs', $Jobs, '--baseline') + $Baseline
  if ($Scenario) { $arguments += @('--scenario', $Scenario) }
  if ($Policies) { $arguments += @('--policies', $Policies) }
  & $python -I -B (Join-Path $PSScriptRoot 'try_policy.py') @arguments
  exit $LASTEXITCODE
} catch {
  [Console]::Error.WriteLine($_.Exception.Message)
  exit 1
}
