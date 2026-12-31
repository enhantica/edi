# pd-neut-cwl_y2o3-spodi: provenance

Built by `tools/cli_projects/build_catalogue_projects.py` (`catalogue_cw_cases.py`).

## Sources

- **Data:** the constant-wavelength neutron pattern of `pd-neut-cwl_y2o3_beta-adp` (FullProf's `y2o3.dat` from
  diffraction-lib's verification folder `pd-neut-cwl_y2o3_beta-adp`, repository `easyscience/diffraction-lib` at
  `0d9f10e4`, as `knowledge/verification/fullprof/pd-neut-cwl_y2o3_beta-adp/` keeps it, with its own sigmas), read
  from its `_data` loop unchanged; licence BSD-3-Clause. It was measured on SPODI at FRM II; the FullProf input's
  title gives a Ge(551) monochromator and 1.548 Å.
- **Model:** the source project's: Y2O3 in `I a -3`, every site's displacement an anisotropic β tensor tied by its site
  symmetry (Y1 on `24d` keeps four components, Y2 on `8b` two, O1 on `48e` six), a Thompson-Cox-Hastings pseudo-Voigt
  with no Lorentzian part, wavelength 1.54822 Å fixed, excluded regions 0-12° and 137.5-180°, the source's 21
  background positions. diffraction-lib has no tutorial for it.

## The start

- **Start:** zero shift 0; U, V, W at one significant figure (0.04, -0.07, 0.1); every β tensor the isotropic
  equivalent of Biso 0.5 (β11 = β22 = β33 = B a*²/4 = 0.001110, off-diagonal 0); coordinates rounded to two decimals;
  cell 10.61 Å; scale 0.1; a flat background at the level read off the pattern.
- **Free (43):** the cell, the four free coordinates, the 12 independent β components, U, V, W, the zero shift, the
  scale and the 21 background points. The source project frees the scale only.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: iterations 5 → 4.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 4 → 2. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 43 | 44 |
| reduced χ² | 1.199 | 1.17 |
| R<sub>wp</sub> | 1.34 % | 1.33 % |

A second fit from the result changes χ² by less than 0.03 %.
