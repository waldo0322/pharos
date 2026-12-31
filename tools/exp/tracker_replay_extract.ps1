# SPDX-License-Identifier: MIT
# Join the completed own looks to their assigned measurements, without rounding IDs.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$work = Join-Path $root 'out/tracker_replay'
$dst = Join-Path $work 'extract'
[void][IO.Directory]::CreateDirectory($dst)
$binary = Join-Path $work 'source/out/build/_units/x_replay/win-release/bin/pharos.exe'
$digest = (Get-FileHash -Algorithm SHA256 -LiteralPath $binary).Hash
$commit = @(Get-Content -LiteralPath (Join-Path $work 'source/SOURCE_COMMIT'))[0].Trim()
$runs = foreach ($t in 1..6) {
    foreach ($r in 0..19) {
        $dir = Join-Path $work ("logs/T{0}/r{1:D2}" -f $t,$r)
        $done = @(Get-ChildItem -LiteralPath $dir -Filter DONE -File -Recurse)
        if ($done.Count -ne 1) { throw "Expected one completed run at $dir" }
        $data = $done[0].Directory.FullName
        $manifest = Get-Content -Raw -Encoding UTF8 (Join-Path $data 'manifest.json') | ConvertFrom-Json
        if ($manifest.run.status -ne 'OK' -or $manifest.run.run_index -ne $r -or
            $manifest.run.scenario_id -ne "SCN-BLAIR-T$t" -or $manifest.run.master_seed -ne '1996' -or
            $manifest.run.policy_name -ne 'EDF') { throw "Wrong run at $dir" }
        if ($manifest.build.exe_sha256 -ne $digest -or $manifest.tool.code.commit -ne $commit) {
            throw "Executable or commit differs at $dir"
        }
        $targets = @(Import-Csv (Join-Path $data 'targets.csv'))
        if ($targets.Count -ne 1) { throw "Expected one target at $dir" }
        $target = $targets[0]
        $det = @{}
        foreach ($d in (Import-Csv (Join-Path $data 'detections.csv'))) {
            if ($det.ContainsKey($d.det_id)) { throw "Duplicate detection at $dir" }
            $det[$d.det_id] = $d
        }
        $rows = foreach ($look in (Import-Csv (Join-Path $data 'looks.csv'))) {
            if ($look.job_state -ne 'DONE' -or $look.track_id -ne $target.primary_track_id) { continue }
            $hit = $look.detected -in '1','true'
            if ($hit -ne ([int]$look.n_det_assigned -eq 1) -or [int]$look.n_det_assigned -gt 1 -or [int]$look.n_opp_updates -gt 0) {
                throw "Unexpected assignment multiplicity at $dir look $($look.look_no)"
            }
            $warn = ''
            if ($hit) {
                $d = $det[$look.det_id]
                if (!$d -or $d.assoc_track_id -ne $look.track_id -or $d.job_id -ne $look.job_id -or $d.t_meas_us -ne $look.meas_t_us) {
                    throw "Unmatched detection at $dir look $($look.look_no)"
                }
                $warn = [int]($d.domain_warn -in '1','true')
            }
            $look | Add-Member -NotePropertyName domain_warn -NotePropertyValue $warn
            $look
        }
        $file = "T{0}_r{1:D2}.csv" -f $t,$r
        if (@($rows).Count) { $rows | Export-Csv -Path (Join-Path $dst $file) -NoTypeInformation -Encoding UTF8 }
        [pscustomobject]@{target=$t;run=$r;track_id=$target.primary_track_id;confirm_us=$target.t_conf_us;
            terminal_state=$target.state;cause=$target.cause;end_reason=$target.del_reason;file=$file;
            looks=@($rows).Count;exe_sha256=$manifest.build.exe_sha256;commit=$manifest.tool.code.commit}
    }
}
$runs | Export-Csv -Path (Join-Path $dst 'runs.csv') -Encoding UTF8 -NoTypeInformation
