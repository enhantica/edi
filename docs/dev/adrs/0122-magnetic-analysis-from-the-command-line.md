# 0122. Magnetic analysis from Python and the command line

- **Status:** Proposed
- **Date:** 2026-12-02

## Context

The Structure and Experiment pages use the magnetic analysis in
[ADR-0078](0078-magnetic-structures.md). The magnetic lessons need the
same marked peaks, ranked propagation vectors and candidate groups in a
notebook and at the terminal.

## Decision

Python and `python -m edi magnetic` use the core operations the app calls.
Peak rows give a position and half width in the instrument's axis units,
and d and its tolerance in ångströms. Search uses the suggested marks or
zero-based indices from the current peak list. Cell sizes count parent
cells. The command line's `peaks`, `find-k` and `groups` commands print
tables. The first two calculate the pattern in memory.

The read-only candidate graph carries the parent group, selected sites,
magnetic cell and candidate nodes. Node indices address that graph, and
each edge gives the index of a subgroup. Level 1 contains the maximal
candidates. The core computes the allowed moment components for a node.
Adding a group validates the graph against the parent and uses the same
edit as the app, preserving scale and texture transfer. Python returns the
added structure names and those that yield no intensity at the measured
reflections. `parameters` chooses what describes each added structure, as
the app's selector does (2026-12-10): `'moments'`, the default, or
`'modes'`, which needs the irreps of k and raises with the reason when
they cannot be computed. The command line's `add` takes
`--parameters moments|modes`. The `add` command saves the edit to a directory. An archive
requires an output directory.

## Consequences

The app, Python and the command line share the peak roles, candidate graph
and allowed moment components.
