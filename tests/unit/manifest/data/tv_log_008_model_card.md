# Model card: SCN-BLAIR-T1 s20261023-r00007

- Tool: PHAROS, specification 1.0.0, code v1.0.0 (commit 0123456789ab, clean)
- Policy: EDF
- Registry hash: a80da5553cdda196; configuration hash (result keys): 1f1085cf50a30c3c
- Result hash: 19137c4d93322608; status: OK
- Standard options only: no (VALIDATION_VARIANT)
- Flags: oracle=0, plugin_lenient=0
- Policy may change: -
- Source target envelope: inside
- Document-level premises: PRM-001, PRM-013
- Class metadata read by: EDF

A `*` after a value marks a change from the default. Deviations lists every deviation registered for the model, including those of variants that this run does not use.

| ID | Description | Role | Variant | Key parameters | Equations | Source | Basis | Deviations | Evidence | Approximation bound |
|---|---|---|---|---|---|---|---|---|---|---|
| MDL-RAD-LINK-v1 | Radar equation and compressed-pulse SNR | WORLD | PUBLISHED | radar.omega0_db=257.6 | EQ-06-001, EQ-06-002, EQ-06-003, EQ-06-004, EQ-06-005, EQ-06-006, EQ-06-007, EQ-06-008, EQ-06-009 | blair1996tr, eq. (2.1)-(2.8); blair1996tr, tab. 2.1 | SOURCE | PRM-601, PRM-602 | TV-RAD-001, TV-RAD-002 | variants differ by 0.17 dB |
| MDL-RAD-LOOKCOMB-v1 | Combining of dwells within a look | WORLD | BLAIR-OR | - | EQ-06-059, EQ-06-060 | blair1996tr, p. 2-1; shnidman2002required, eq. (1)-(7); barton2005universal | DESIGN | PRM-516, PRM-622 | TV-RAD-017, TV-RAD-025, TV-RAD-026 | exact chi-square Pd |
| MDL-RRM-PFA-v1 | False-alarm probability (common constant) | CONTROL | DECLARED | radar_control.pfa_lin=1e-06 | EQ-08-028 | blair1996tr, p. 2-7 | DESIGN | PRM-619 | TV-RAD-015, TST-RRM-016 | none |
| ALG-EDF-v1 | Static periodic requests with NP-EDF dispatch | CONTROL | STATIC | - | EQ-09-001, EQ-09-004 | jeffay1991nonpreemptive | DESIGN | - | TV-ALG-001, TST-ALG-006 | none |

| Index | ALG ID | Variant | Layers | L2 mode | Requires may change | Declared WCET (us) | Class metadata | RNG |
|---|---|---|---|---|---|---|---|---|
| 0 | ALG-EDF-v1 | STATIC | L1 | - | - | - | yes | no |
