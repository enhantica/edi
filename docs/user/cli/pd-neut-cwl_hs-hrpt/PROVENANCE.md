# pd-neut-cwl_hs-hrpt — provenance

Herbertsmithite, ZnCu₃(OD)₆Cl₂, against HRPT (PSI) constant-wavelength neutron powder data.

## Sources

- **Model:** diffraction-lib's tutorial `refine-hs-hrpt` (develop `cb2cda7b`): the R-3m structure, its
  sites, the wavelength 1.89 Å, the Bérar-Baldinozzi asymmetric pseudo-Voigt, and every parameter the
  tutorial frees in any of its four stages.
- **Data:** `data/hs-hrpt.xye`, dataset `meas-hs-hrpt` of the repository `easyscience/diffraction` at
  commit `3ec801667904578ea39f1a4f4aa941866543a669` (path `data/measured/hs-hrpt.xye`), sha256
  `6aaaf3318eb83e85adaa11082d7b49249aa85f593f0e8be85e33ce3c231ca4ef`, licence BSD-3-Clause. The
  project embeds its 3220 points unchanged (2θ, counts, uncertainty).

## Start

The start a user's own measurement would have, built by `tools/cli_projects/build_catalogue_projects.py`:
zero shift 0; U, V, W at the tutorial's one-significant-figure values (0.1, −0.2, 0.2) with mixing η 0.5
and all four asymmetry coefficients 0; Biso 0.5 on every site; the tutorial's free coordinates to two
decimals (Cl z 0.197 becomes 0.2); a flat line-segment background of ten points at the 10th percentile
of the counts; scale 0.5; the tutorial's cell (6.85, 14.1 Å). Free: cell a and c, scale, zero shift,
U, V, W, η, the four asymmetry coefficients, the ten background points, O x/z, Cl z, H x/z and every
Biso (32 parameters).

## Differences from the tutorial

- diffraction-lib's Bérar-Baldinozzi profile carries the Thompson-Cox-Hastings X and Y; edi's
  carries one pseudo-Voigt mixing η (`mixing_eta_0`, with `mixing_eta_1` fixed at 0), so η replaces Y.
- The tutorial estimates its background automatically before fitting; here the background starts
  flat.
- The tutorial frees its parameters in four stages; here they are free together from the start.
- The tutorial's minimizer tolerance setting is left out; edi uses its own minimizer.

## Result from this start (local diagnostic)

From this start edi converges in 9 iterations to R<sub>wp</sub> 5.30 % and reduced χ² 2.15, with a
6.86399 Å, c 14.1417 Å and scale 0.5115. diffraction-lib's own tutorial record reports R<sub>wp</sub>
5.05 %, reduced χ² 1.95, a 6.86397 Å, c 14.1418 Å and scale 0.511.

## The check against FullProf

FullProf and edi write the Bérar-Baldinozzi asymmetry in different forms, and no mapping of the four
coefficients makes them agree; crysta tracks this difference in the asymmetry convention as a known issue.
So `expected.json` compares the full model with FullProf's on R<sub>wp</sub>, within 5 %, and on the number
of free parameters only. Every other fitted value is compared on a second fit of both programs with the four
coefficients fixed at 0: the record's `asymmetry-off` variant against FullProf's fit in
`knowledge/fitting/fullprof/pd-neut-cwl_hs-hrpt/asymmetry-off/`.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 9 → 8; asymmetry-off iterations 7 → 6.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 8 → 6; asymmetry-off iterations 6 → 4. No `reference`
value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 32 | 31 |
| reduced χ² | 2.152 | 1.984 |
| R<sub>wp</sub> | 5.30 % | 5.02 % |

A second fit from the result changes χ² by less than 0.03 %.

### Values of FullProf for the former model

`expected.json` keeps these values of FullProf under `references`, with their limits. They are compared with a fit of
the former example, kept unchanged in `tests/fixtures/projects/pd-neut-cwl_hs-hrpt`. They belong to the former model.
The project now frees the slope of the mixing (`mixing_eta_1`), fixes the asymmetry coefficient a₁ at 0, has nine
background points instead of ten, and fits 10–160° instead of the whole pattern.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| R<sub>wp</sub> | 0.053 | 0.0027 | 0.05300751 | 0.05022375 |
| Zn, B iso (asymmetry-off) | 0.3275919 | 0.13 | 0.276981 | 0.1443287 |
| Cu, B iso (asymmetry-off) | 1.556277 | 0.083 | 1.527908 | 1.386025 |
| O, B iso (asymmetry-off) | 1.132403 | 0.08 | 1.096298 | 0.9158604 |
| Cl, B iso (asymmetry-off) | 1.460644 | 0.081 | 1.399229 | 1.20052 |
| H, B iso (asymmetry-off) | 2.560813 | 0.087 | 2.496715 | 2.347752 |

From the former start the present model ends at the same reduced χ² (1.984), so the model makes the difference, not
the start.

### Values of FullProf for the present model

FullProf fitted the model the project has now once at authoring time on 1 January 2027, with all four asymmetry
coefficients at 0. Its asymmetry has another form than edi's, so `expected.json` compares its values with the
`asymmetry-off` variant only, never with the full model. The record is
`knowledge/fitting/fullprof/pd-neut-cwl_hs-hrpt/present-model-asymmetry-off`. The limits are the former ones, two s.u. of edi's fit.

| | FullProf, present model | FullProf, former model | Limit |
| --- | --- | --- | --- |
| Zn, B iso | 0.1792157 | 0.3275919 | 0.1287932 |
| Cu, B iso | 1.400499 | 1.556277 | 0.08787093 |
| O, x | 0.2063011 | 0.2064388 | 0.0003203844 |
| O, z | 0.06098303 | 0.06083844 | 0.0002702193 |
| O, B iso | 0.9437912 | 1.132403 | 0.08903201 |
| Cl, z | 0.1967123 | 0.1966918 | 0.0002380484 |
| Cl, B iso | 1.255073 | 1.460644 | 0.08923834 |
| H, x | 0.1323932 | 0.1325376 | 0.0003182299 |
| H, z | 0.08970686 | 0.08967279 | 0.0002635701 |
| H, B iso | 2.396408 | 2.560813 | 0.09225323 |
| cell a | 6.861206 | 6.861319 | 0.0002894085 |
| cell c | 14.1352 | 14.1354 | 0.0007500507 |

The values of the former model stay under `references`, the coordinates and cell edges included.
