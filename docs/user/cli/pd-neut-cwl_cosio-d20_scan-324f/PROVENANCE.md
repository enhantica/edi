# pd-neut-cwl_cosio-d20_scan-324f — provenance

The owner's scan that goes down AND up in one run (*"Use this for testing - it goes up and
down"*). Copied **byte-identical** from the owner's local project
`edi/tmp/projects/cosio-d20-scan-324f` (2026-09-25) — the `project/` tree, nothing else: 324 D20
patterns of Co2SiO4, `01_001`–`01_162` measured cooling from 497.379 K to 50.414 K and
`02_001`–`02_162` the same temperatures warming back, plus the project's own four `.edi` files.
Each file's SHA-256 is recorded in `tests/fixtures/c11_t62/scan-inputs.json`, taken directly from
the source tree; the copy matches it file for file.

Before the downward pass reproduced the sequential basin trap measured: every downward file from
340.723 K to 70.225 K failed, while the upward pass over the byte-identical files converged. Its
origin was a reflection at the 180° Bragg limit painting a pedestal over the high-angle data; with
crysta's generation limit fixed, both passes converge at all 324 files.

`expected.json` carries `n_free` — counted from the model's free parameters, an independent
reference — and the terminal record of this project's own fit as **regression pins** (`kind`
recorded per value): they gate drift, not correctness. The terminal record describes the last file,
`02_162` (497.379 K, upward): reduced χ² 4.805953672 after 4 iterations, measured by `python -m edi fit`
of this project on edi `5c0ddf9` linked against crysta `9c1caaec`, `OMP_NUM_THREADS=1` (after the
Bragg-limit fix and the frozen generation limit, crysta `8b95cccc`; 4.805622 before the fix, 4.806071 before
the freeze). The temperatures repeat between the two passes, so no `results[<T>]` key is unique and none is
pinned.

## Full directional acceptance

The terminal pin above checks CLI record drift only. It cannot establish the
downward branch at earlier temperatures. The complete numerical acceptance is
crysta, invoked explicitly with
`--backend edi-cli --project <this project> --output <new evidence directory>`
using edi's Python environment. It runs the real CLI on a fresh copy, requires
all 324 converged rows in original order, proves that each downward observation
is byte-identical to its upward partner, and compares all 162 pairs with a
two-sided absolute reduced-chi-square tolerance of 0.08. No independent-start
value or terminal value substitutes for this comparison. `per-temperature.tsv`
records every comparison; `evidence.json` retains every row, including on failure.

This uninterrupted fit exceeds the 5 s system-test bound (15.323 s at edi
`674cec5` consuming crysta `8d58b295`. It is an
offline acceptance command, not a newly added CI test or a costly shared fixture.
The paired-input check and comparison refusal tests run in CI within their tier
bounds. Frozen FullProf profile and downward-prefix controls remain in crysta;
no acceptance command executes fp2k.

**Re-pinned with the constraint restored.** The project now declares the CoSiO tutorial's aliases and
`biso_Co2 = biso_Co1`. Co1 Biso is free from the tutorial's declared start, 0.3 (the copy had it fixed at 0.01), Co2
Biso follows it, and the stale fit-start row of Co2's Biso is gone. The terminal reduced χ² moved 4.805953672 →
4.800664903, still at 4 iterations, measured by `tools/checks/cli_projects.py --project` against crysta `91a319e2`,
`OMP_NUM_THREADS=1`. `n_free` did not move: one Co Biso is free before and after.

## Catalogue metadata

`project/project.edi` carries the app's example metadata (ADR-0031, the owner's enrichment of 2026-10-09): its
title and description name the sample and scan, and `_metadata.purpose`, `.dimensionality`, `.instrument`,
`.facility` and `.polarisation` were added. Every other file is unchanged.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 4 → 3.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; a refused step on a
magnetic moment is retried at the length a quadratic model of the residual predicts; the default descent now runs fast
descent and the ladder for three iterations each from the start and continues with the one at the lower χ². Measured
with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`, `OMP_NUM_THREADS=4`:
iterations 3 → 1. No `reference` value moved.

**Re-pinned 2026-12-30.** The pinned crysta program at `2f5fbbb268c5b8c107dd03dd9259ade3d348b6dd` fitted the
exact staged template with `crysta fit <copy> --dry --verbosity full` and `OMP_NUM_THREADS=1`.
The edi run agreed at machine-report precision. `iterations` 1 → 3.
The original reference quantities and all comparison bounds still apply.
Raw crysta record SHA-256 `d19d250c62a0839bc6f18e1938c9f01d3c044ce684bed85e3a84a5e3f256804f`.
