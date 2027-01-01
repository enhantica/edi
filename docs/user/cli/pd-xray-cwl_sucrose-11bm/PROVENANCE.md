# pd-xray-cwl_sucrose-11bm: provenance

## Sources

- **Data:** `11bmb_8716.fxye` (sha256 `0971eebded2fdc6d8ae81a228325b2075ac45f6605da67468750e16ec23ecadd`), sucrose at
  100 K, 0.5° to 50° 2θ in steps of 0.001°. The project keeps the 22 053 points from 1.5° to 23.55°, which is
  d ≥ 1.0125 Å, with the file's intensities and uncertainties.
- **Instrument:** the start values of the wavelength, polarisation, U, V, W, X, Y, S/L and D/L come from
  `data/11bmb_8716.prm`. Its wavelength is this run's, equal to the data file's 0.413259 Å. Its profile is not: the file's
  header reads `11-BM profile SRM 660a (LaB6) fit (Feb 2009)`, and the scan is of 26 July 2012. 11-BM's files of other
  years hold the same profile.

## The start

The cell was found from the positions of 44 strong peaks between 1.5° and 9° and starts at 10.81, 8.664, 7.717 Å and
102.98°, a little off so that a fit has something to do. The background points are the lower envelope of the pattern. U
and V keep the values of `data/11bmb_8716.prm`; W, X, Y and S/L are free, with D/L tied to S/L, because that file is a
start only: between 3° and 12° it is 10 to 35 % broader than the measured peaks. The project does not name it as its
instrument file.

The project stores the 797 intensities that this fit extracted, to three figures; without them the pattern would open
with one common value for every reflection, far above the data. At the start the reduced χ² is 66.9 and R<sub>wp</sub>
28.5 %, against 1.871 and 4.76 % after the fit. A fit without the stored intensities ends at the same place.

## References

FullProf.2k 8.40 (Feb2026) fitted the same points once at authoring time, 16 December 2026, as a Le Bail fit (`Jbt=2`,
a fixed scale, no atoms) with the same 28 free parameters, started from the cell 10.80938, 8.66354, 7.71471 Å, 102.98336°. It
converged at cycle 56. No test runs FullProf.

FullProf skips the first six lines of an x, y, s.u. data file as comments, so the file it read has six comment lines
before the points; its output counts all 22 053.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| `n_points_fitted` | reference | 22053 | `fullprof/le-bail.out`, the points read; also the rows of the data file between 1.5° and 23.55° |
| `rwp` | reference | 0.0508 | `fullprof/le-bail.out`, R<sub>wp</sub> 5.08 % without background correction; compared within 10 % |
| `param.cell_length_a.value` | reference | 10.810481 Å | `fullprof/le-bail.out`, compared within 0.0002 Å |
| `param.cell_length_b.value` | reference | 8.6646309 Å | the same |
| `param.cell_length_c.value` | reference | 7.7159133 Å | the same |
| `param.cell_angle_beta.value` | reference | 102.98309° | the same, within 0.0003° |

edi's Pawley fit gives 10.81031, 8.66448, 7.71579 Å and 102.98321°, and R<sub>wp</sub> 4.76 %. The cells differ by
less than 2 parts in 100 000, more than their s.u.: a Le Bail fit stops where its shared-out intensities no longer move,
which is not exactly the χ² minimum, and the zero shift and the cell are correlated (0.0015° in FullProf, 0.0013° in
edi). Pawley minimises χ² over the intensities as well, so its R<sub>wp</sub> is expected at or a little below Le
Bail's. `n_free` is not a reference: the number of intensities depends on how reflections tie.

## Files (sha256)

- `fullprof/le-bail.inp` `0390b30910af4a40baccac3f5f3d5176970d9d825a057aed1415a1cbddc23a55`
- `fullprof/le-bail.out` `7dfedcabab12c7ea2eca39e18419b32c185e4299ea4fa453773e7c4b0ddd00a2`
- `data/11bmb_8716.prm` `ef606d5620cc8c8d9e7b712e1ba6113c9628e83f085835a2d477d4cd4d0d312c`

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 28 | 30 |
| reduced χ² | 1.871 | 1.74 |
| R<sub>wp</sub> | 4.76 % | 4.59 % |

A second fit from the result changes χ² by less than 0.03 %.

### A value of FullProf for the former model

`expected.json` keeps this value of FullProf under `references`, with its limit. It is compared with a fit of the
former example, kept unchanged in `tests/fixtures/projects/pd-xray-cwl_sucrose-11bm`. It belongs to the former model,
with U and V fixed; the project now frees them.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| cell a | 10.81048 | 0.0002 | 10.81031 | 10.81028 |

From the former start the present model ends at the same reduced χ² (1.74), so the model makes the difference, not the
start.

### Values of FullProf for the present model

FullProf fitted the model the project has now, with U and V free, once at authoring time on 1 January 2027, again as a
Le Bail fit. The record is `knowledge/fitting/fullprof/pd-xray-cwl_sucrose-11bm/present-model`.

| | FullProf | edi | Difference | Limit |
| --- | --- | --- | --- | --- |
| R<sub>wp</sub>, all non-excluded points | 4.84 % | 4.59 % | 5.2 % of it | 6 % of it |
| cell a | 10.810325 Å | 10.810278 Å | 0.000047 Å | 0.00007 Å |
| cell b | 8.6645174 Å | 8.6644536 Å | 0.000064 Å | 0.00007 Å |
| cell c | 7.7158175 Å | 7.7157697 Å | 0.000048 Å | 0.00007 Å |
| cell beta | 102.98308° | 102.98322° | 0.00014° | 0.0002° |

The two programs end at slightly different cells for the reason given under References, a Le Bail against a Pawley fit.
The limits are no wider than these differences need. FullProf's second R<sub>wp</sub>, 4.78 %, counts only the points with
Bragg contributions; edi counts all of them. The values of the former model stay under `references`.
