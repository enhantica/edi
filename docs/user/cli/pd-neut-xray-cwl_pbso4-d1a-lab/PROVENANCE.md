# pd-neut-xray-cwl_pbso4-d1a-lab — provenance

PbSO4 from the Rietveld round robin (R. J. Hill, J. Appl. Cryst. 25, 589, 1992), fitted against two patterns at once:
the D1A (ILL) constant-wavelength neutron pattern and the laboratory Cu Kα X-ray pattern. One structure is linked to
both experiments, so the X-ray pattern fixes the cell and the neutron wavelength is fitted from its start at D1A's 1.91 Å.

## Sources

| file | origin |
| --- | --- |
| `data/pbso4-d1a.xys` | diffraction-lib's dataset `meas-pbso4-d1a` (`measured/pbso4-d1a.xys`) |
| `data/pbso4-xray.xys` | diffraction-lib's dataset `meas-pbso4-xray` (`measured/pbso4-xray.xys`) |
| `project/` | built by `tools/cli_projects/build_catalogue_projects.py` from the two files above |

Both files come from the data repository `easyscience/diffraction` at commit
`3ec801667904578ea39f1a4f4aa941866543a669`, licensed BSD-3-Clause, and match the sha256 its `index.json` records:

| file | sha256 |
| --- | --- |
| `pbso4-d1a.xys` | `0ebfd3ed320a908a6c9418cac927d2e2ef47e168ad1d9b84bfe67d191826fdf8` |
| `pbso4-xray.xys` | `1d4508a6296bc00f1858d1833502cb524394c80900f986f2771df1d6ad797855` |

They hold the same points as the D1A and X-ray patterns of `pd-neut-cwl_pbso4_beba-asymmetry` and
`pd-xray-cwl_pbso4-lab_round-robin`. The model follows diffraction-lib's tutorial `refine-pbso4-joint` (develop
`cb2cda7b`): space group, cell start, wavelengths, background positions, excluded X-ray regions and the joint fit.

## The start

The project starts the way a user's own measurement would: zero shift 0 on both patterns, the peak profile only roughly
right (U, V, W to one significant figure, mixing 0.5, asymmetry 0), Biso 0.5 on every site, the coordinates of the
round-robin structure rounded to two decimals, and a flat background at the level read off each pattern (the tenth
percentile of the fitted intensities: 200 counts for D1A, 140 for the X-ray pattern). The free set is what a user fits
here: the cell, every free coordinate and Biso, both scales and zero shifts, both profiles with their asymmetry, the
eight D1A background points, the six Chebyshev terms of the X-ray background and the neutron wavelength (52 parameters).
The X-ray wavelengths are fixed: they set the scale of the cell. With the neutron wavelength held at 1.91 Å the cells of
the two patterns differ by about 0.11 % in a, b and c alike, and reduced χ² is 3.92 instead of 3.18.

## Differences from the tutorial

- The tutorial fixes the profile and background at a converged fit and frees only the cell, Biso, scales, zero shifts
  and neutron wavelength; here they start rough and are free as well.
- diffraction-lib's Bérar-Baldinozzi profile has the Thompson-Cox-Hastings Lorentzian terms; edi's has a pseudo-Voigt
  mixing parameter (`mixing_eta_0`) in their place.
- The X-ray polarization (coefficient 0.5, monochromator 2θ 26.565°) and the Bérar-Baldinozzi limits (180° neutron,
  160° X-ray) and profile cutoffs are those of edi's two single-pattern PbSO4 projects, which were checked against
  FullProf; the tutorial gives 0.58 and 28°.
- The tutorial's minimizer tolerance setting is left out; edi fits with its own minimizer.

## The check against FullProf

FullProf and edi write the Bérar-Baldinozzi asymmetry in different forms, and no mapping of the four
coefficients makes them agree; crysta tracks this difference in the asymmetry convention as a known issue.
FullProf's fits also hold the neutron wavelength at 1.91 Å. So `expected.json` compares two further fits of edi with them,
both with that wavelength held. The `wavelength-held` variant is the full model, compared on R<sub>wp</sub>, within 5 %,
and on the number of free parameters. The `asymmetry-off` variant also fixes the four coefficients at 0 in both
programs and is compared on every other fitted value, against FullProf's fit in
`knowledge/fitting/fullprof/pd-neut-xray-cwl_pbso4-d1a-lab/asymmetry-off/`. The fit of the project itself, with the
wavelength free, keeps edi's own result.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: iterations 12 → 9; asymmetry-off iterations 18 → 15. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 52 | 47 |
| reduced χ² | 3.182 | 2.805 |
| R<sub>wp</sub> | 5.23 % | 4.91 % |

A second fit from the result changes χ² by less than 0.03 %.

In the laboratory pattern U and V are fixed at 0 and W, X and Y are free.

### Values of FullProf for the former model

`expected.json` keeps these values of FullProf under `references`, with their limits. They are compared with a fit of
the former example, kept unchanged in `tests/fixtures/projects/pd-neut-xray-cwl_pbso4-d1a-lab`. They belong to the
former model, with the Bérar-Baldinozzi pseudo-Voigt profile; the project now has the Thompson-Cox-Hastings profile
with Finger-Cox-Jephcoat asymmetry.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| O1, B iso (asymmetry-off) | 2.160633 | 0.1 | 2.159262 | 1.98619 |
| O2, B iso (asymmetry-off) | 1.720398 | 0.098 | 1.718889 | 1.514359 |
| O3, B iso (asymmetry-off) | 1.539332 | 0.067 | 1.535007 | 1.374067 |
| cell a (asymmetry-off) | 8.47191 | 0.00023 | 8.471936 | 8.473108 |
| cell b (asymmetry-off) | 5.392858 | 0.00015 | 5.392876 | 5.393548 |
| cell c (asymmetry-off) | 6.952913 | 0.00021 | 6.95293 | 6.953875 |

From the former start this variant of the present model ends at the same reduced χ² (10.439), so the model makes the
difference, not the start.
