# 0121. Magnetic analysis from the command line

- **Status:** Proposed
- **Date:** 2026-12-02

## Context

The Structure and Experiment pages use the magnetic analysis in
[ADR-0078](0078-magnetic-structures.md). The magnetic lessons need the
same marked peaks, ranked propagation vectors and candidate groups at the
terminal.

## Decision

`python -m edi magnetic` provides `peaks`, `find-k`, `groups` and `add`.
These commands use the core operations the app calls. The first three print
tables. Peak marking and k-vector search calculate the pattern in memory.
Search uses the suggested marks, or the listed zero-based indices supplied
by the learner. Cell sizes count the parent cells in a candidate magnetic cell.

The candidate index addresses a node in the graph for the supplied parent
and choice of sites. Adding a group uses the same edit as the app and
preserves the candidate's scale and texture transfer. The add command saves
the edit to a directory. An archive requires an output directory.

## Consequences

The application and command line share the peak roles, candidate graph and
allowed moment components. The command-line entry points use private Python
bindings to call the core.
