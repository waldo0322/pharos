<!-- SPDX-License-Identifier: MIT -->
<!-- src/plugins/ext_classfp/README.md -- definition of ALG-EXT-CLASSFP-v1 (00 0.6.5) -->
# ALG-EXT-CLASSFP-v1 Fixed priority by class weight (example)

This example L2 extension dispatches jobs by class weight in key mode. Select one L1 owner and at most one owner per layer.
With ALG-EDF-v1, the GUI shows Static+CLASSFP.

## EXT:rule

- Rule: key (k0, k1) = (-w, 0), where w is JobView::weight. The host appends (d, r, JobId) (CH08 EQ-08-013).
  Jobs of a larger class weight start first. Jobs of equal weight start in NP-EDF order.
- Host jobs: INIT and CONFIRM jobs carry the class weight of their track. SEARCH jobs carry search.weight (CH08 8.2.1).
- Variant: STANDARD (only). Parameters, decision kinds, counters, random numbers, permissions: none.
- Plugin API: 1.0 or later.
- With equal weights, the host starts jobs in NP-EDF order (CH08 EQ-08-012). The result hash matches the same
  run with ALG-EDF-v1 alone.
