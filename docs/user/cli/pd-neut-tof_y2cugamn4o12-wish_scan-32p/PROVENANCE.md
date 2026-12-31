# pd-neut-tof_y2cugamn4o12-wish_scan-32p: provenance

**Data.** Measured on WISH at ISIS and described in A. A. Belik, D. D. Khalyavin, Y. Matsushita and K. Yamaura,
*Inorg. Chem.* **61**, 14428–14435 (2022), [doi:10.1021/acs.inorgchem.2c02343](https://doi.org/10.1021/acs.inorgchem.2c02343).
The files are the runs 45350 (1 K), 45351 to 45380 (5 to 150 K in steps of 5 K) and 45381 (200 K). The 160 GSAS files as
measured, five pairs of banks for each run, are in the data collection as `pd-neut-tof_y2cugamn4o12-wish_measured`.

**Project.** Made in the app. A FullProf input of run 45351 was opened, which gives four experiments, one for each pair of
banks in use, and the crystal and the magnetic structure. The magnetic symmetry analysis of the crystal structure then
gave one structure in the magnetic space group P4₂/nm′c′ (137.513), with k = (0, 0, 0) and moments on the Cu and Mn
sites, which took the place of the two. The crystal structure, then out of the fit, was removed. The four were fitted
jointly. The 160 files were then loaded
at once as a series, where edi gave each file to the experiment of its detector angle. The fifth pair, at 27°, has no
experiment and was left out. Last, the four experiments were put in one dataset and named after their banks. Each file
in `scan` holds time of flight, intensity per microsecond and its s.u., with the temperature in a `TEMP` line.

The project links these 128 files instead of holding them
([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)). The first bank's experiment names the data collection
entry `pd-neut-tof_y2cugamn4o12-wish_scan-32p-scan-files`, the number of files, their total size and the digest of their
list. `scan` is what the collection publishes as that entry. The other three banks hold the template point's data.

**Expected values.** `expected.json` checks the template point (run 45350) fitted alone on its four banks
(`"template": true`). `n_free` is the number of parameters the FullProf input frees, which the one structure frees as well. The reduced χ² and the number of
iterations are regression pins. Run 45350 holds about five times the counts of the others, so its χ² is the
highest of the series.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 123 | 122 |
| reduced χ² of the first point, 1 K, fitted alone | 40.14 | 40.31 |
| reduced χ² of the last point, 200 K | 7.581 | 7.581 |
| R<sub>wp</sub> of the last point, 200 K | 4.59 % | 4.59 % |

The A″ moment of Mn is tied to A′. `expected.json` holds the first point, `live-quality.json` every point. The patterns at 1 K and 150 K were counted five and four times longer, so their χ² is higher, 40 and 28; the weighted profile R factors compare.
