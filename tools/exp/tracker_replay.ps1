# SPDX-License-Identifier: MIT
# Replay the six benchmark targets from the repository root.
param([ValidateSet('Build','Runs','Replay')][string]$Stage = 'Replay')
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$work = Join-Path $root 'out/tracker_replay'
$source = Join-Path $work 'source'
$exe = Join-Path $source 'out/build/_units/x_replay/win-release/bin/pharos.exe'
$folders = 'cmake','src','include','tests','registry','schemas','presets','scenarios','campaigns','third_party','tools/build','tools/regtool','tools/registry','tools/schema'
Push-Location $root
try {
    if ($Stage -eq 'Build') {
        # BuildInfo.cmake uses SOURCE_COMMIT in an exported tree.
        $meta = (Get-Content -Encoding UTF8 -LiteralPath .git).Substring(8)
        $ref = (Get-Content -LiteralPath (Join-Path $meta HEAD)).Substring(5)
        $common = Get-Content -LiteralPath (Join-Path $meta commondir)
        $commit = Get-Content -LiteralPath (Join-Path (Join-Path $meta $common) $ref)
        if ($commit -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid source commit' }
        if (Test-Path (Join-Path $source '.git')) { throw 'Expected an exported source tree' }
        foreach ($folder in $folders) {
            $dest = Join-Path $source $folder
            [void][IO.Directory]::CreateDirectory($dest)
            & robocopy.exe (Join-Path $root $folder) $dest /E /XD .git /NFL /NDL /NJH /NJS /NP | Out-Null
            if ($LASTEXITCODE -ge 8) { throw "Source copy failed for $folder" }
        }
        Copy-Item CMakeLists.txt,CMakePresets.json -Destination $source
        Set-Content -LiteralPath (Join-Path $source SOURCE_COMMIT) -Encoding ascii -Value $commit
        $units = 'base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;policies_l2;policies_l1;logs;manifest;eval_core;eval_stats;scenario;runctx;campaign;tv_pipeline;cli'
        $deps = (Join-Path $root 'out/_deps/catch2').Replace('\','/')
        & (Join-Path $source 'tools/build/build.ps1') -Tag x_replay -Units $units -NoTest -Target pharos -Preset win-release -Define "PILOT_CATCH2_PREFIX=$deps,PILOT_REGISTRY_PY=OFF"
        if (!(Test-Path $exe)) { throw 'Missing release executable' }
    } elseif ($Stage -eq 'Runs') {
        foreach ($t in 1..6) {
            foreach ($r in 0..19) {
                $dir = Join-Path $work ("logs/T{0}/r{1:D2}" -f $t,$r)
                if (@(Get-ChildItem -LiteralPath $dir -Filter DONE -Recurse -ErrorAction SilentlyContinue).Count -eq 1) { continue }
                & $exe --run "scenarios/scn_blair_t$t.toml" --run-index $r --out $dir --set "logging.level='L3'"
                if ($LASTEXITCODE -ne 0) { throw "Run failed for T$t index $r" }
            }
        }
    } else {
        & (Join-Path $PSScriptRoot 'tracker_replay_extract.ps1')
        $matlab = Join-Path $env:ProgramFiles 'MATLAB/R2026b/bin/matlab.exe'
        & $matlab -wait -batch "addpath('tools/exp'); tracker_replay"
        if ($LASTEXITCODE -ne 0) { throw "MATLAB exit $LASTEXITCODE" }
    }
} finally {
    Pop-Location
}
