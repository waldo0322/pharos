<!-- SPDX-License-Identifier: MIT -->
<!-- src/plugins/ext_classfp/README.md -- definition of ALG-EXT-CLASSFP-v1 (00 0.6.5) -->
# ALG-EXT-CLASSFP-v1 Fixed priority by class weight (example)

- Purpose: example L2 plugin of Appendix G of the PHAROS specification (G.4). Not a built-in policy.
- Layer: L2, key mode. Use it with one L1-only plugin, for example ALG-EDF-v1 (policy name EDF+CLASSFP).
- Rule: key (k0, k1) = (-w, 0), where w is JobView::weight. The host appends (d, r, JobId) (CH08 EQ-08-013).
  Jobs of a larger class weight start first. Jobs of equal weight start in NP-EDF order.
- Host jobs: INIT and CONFIRM jobs carry the class weight of their track. SEARCH jobs carry search.weight (CH08 8.2.1).
- Variant: STANDARD (only). Parameters, decision kinds, counters, random numbers, permissions: none.
- Plugin API: 1.0 or later.
- Property: with equal weights the start order is the host NP-EDF order (CH08 EQ-08-012), so a run gives the
  same result hash as the same run with the policy ALG-EDF-v1 alone (Appendix G G.4.7).
