# SPDX-License-Identifier: MIT
# One row per arm and trajectory of the SINGLE campaign (single.toml), from the campaign folder.
#   python results/VALIDATION/single_summary.py <campaign folder> <output csv>
import csv
import math
import statistics
import sys
from pathlib import Path


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream)


def paths(root, cell, n):
    return [root / f"c{cell:05}" / f"r{i:05}" for i in range(n)]


root = Path(sys.argv[1])
single = []
for c in range(18):
    m = {int(r["e"]):r for r in rows(root / "batch_cells.csv") if r["cell"] == str(c)
         and r["group"] == "ALL" and r["row_kind"] == "DESC" and r["e"] and r["estimate"]}
    def val(e):
        return float(m[e]["estimate"])
    intervals = []
    total = no_assigned = no_return = 0
    all_misses = all_looks = 0
    own_track_looks = own_track_misses = 0
    for i,d in enumerate(paths(root, c, 30)):
        assert (d/"DONE").is_file()
        for r in rows(d/"quant.csv"):
            if r["e"] == "33":
                intervals.extend([int(float(r["value"]))] * int(r["count"]))
        tracks = list(rows(d/"tracks.csv"))
        assert len(tracks)==1 and tracks[0]["t_confirm_us"]
        tr = tracks[0]
        all_misses += int(tr["n_misses"])
        all_looks += int(tr["n_hits"]) + int(tr["n_misses"])
        summary = list(rows(d/"summary.csv"))
        num_track = int(next(r["b"] for r in summary if r["e"]=="89" and r["group"]=="ALL"))
        num_host = int(tr["n_looks"]) - num_track
        assert num_host >= 8
        warnings = int(next(r["value"] for r in summary if r["metric"]=="WARN_COUNT" and r["group"]=="W-MONODOMAIN"))
        assert num_host==8 or warnings==0
        # One target, immediate confirmation at eight fixes, one dwell per INIT.
        # A domain-warning detection is the only assigned INIT hit without a fix.
        num_missed = num_track - (int(tr["n_hits"])-8)
        assert 0 <= num_missed <= int(tr["n_misses"])
        own_track_looks += num_track
        own_track_misses += num_missed
        assert (d/"looks.csv").is_file() == (i < 2)
        if i < 2:
            missed_before, total_before = no_assigned, total
            det = {r["job_id"] for r in rows(d/"detections.csv")}
            for r in rows(d/"looks.csv"):
                if r["task_kind"] == "TRACK" and r["job_state"] == "DONE":
                    total += 1
                    no_assigned += r["detected"] == "0"
                    no_return += r["job_id"] not in det
            assert no_assigned-missed_before==num_missed and total-total_before==num_track
    assert len(intervals) == int(m[32]["n_samples"])
    assert math.isclose(val(32), statistics.mean(intervals)) and max(intervals) == val(33)
    quart = [x/1e6 for x in statistics.quantiles(intervals,n=4,method="inclusive")]
    single.append(dict(trajectory=c%6+1, arm=m[1]["arm"], n=int(m[1]["n_targets"]),
        failures=round(val(1)*30), ci_low=float(m[1]["ci_lo"]), ci_high=float(m[1]["ci_hi"]),
        f0=round(val(2)*30), f1=round(val(3)*30), f2a=round(val(4)*30),
        f2b=round(val(5)*30), f3=round(val(6)*30), pairs=len(intervals),
        mean_s=val(32)/1e6, q1_s=quart[0], median_s=quart[1], q3_s=quart[2], max_s=val(33)/1e6,
        dwells=val(89), track_occ=val(36), rms_pos_update=val(10), rms_vel_update=val(11),
        rms_pos_grid=val(64), rms_vel_grid=val(65), detail_track_looks=total,
        detail_no_return=no_return, detail_no_assigned=no_assigned,
        all_look_assigned_misses=all_misses, all_look_count=all_looks,
        track_look_assigned_misses=own_track_misses,track_look_count=own_track_looks))
with open(sys.argv[2], "w", newline="", encoding="utf-8") as stream:
    w = csv.DictWriter(stream, fieldnames=single[0])
    w.writeheader()
    w.writerows(single)
