# pd-xray-cwl_lam7o3-p021 — provenance

A high-entropy perovskite, La(Ti,Cr,Mn,Fe,Co,Ni,Cu)O₃, against a synchrotron X-ray powder pattern
from the P02.1 beamline at PETRA III.

## Sources

- **Model:** diffraction-lib's tutorial `refine-lam7o3-p021` (develop `cb2cda7b`): the Pnma structure
  with seven cations sharing the B site in equal parts, the constraints tying the six other B-site
  displacements to Ti's and O2's to O1's, the wavelength 0.207109 Å, the pseudo-Voigt with
  Thompson-Cox-Hastings broadening (Y fixed at 0, as the tutorial has it), the excluded regions below
  2° and from 15° to 20°, and every parameter the tutorial frees.
- **Data:** `data/hep7c-xray-synchrotron.dat`, dataset `meas-hep7c-xray-synchrotron` of the repository
  `easyscience/diffraction` at commit `3ec801667904578ea39f1a4f4aa941866543a669` (path
  `data/measured/hep7c-xray-synchrotron.dat`), sha256
  `9337ae90cff8bba8dec359dc768c937767f8fd6e0305b6c2c916b9f3963d9a01`, licence BSD-3-Clause. The file
  has no uncertainties; the project gives each point √I, and 1 where I < 1 (only zero counts, all in
  the excluded region), as diffraction-lib's loader does.

## Start

The start a user's own measurement would have, built by `tools/cli_projects/build_catalogue_projects.py`:
zero shift 0; U, V, W and X at the tutorial's values, already one significant figure (0.04, −0.01, 0.001,
0.1); Biso 0.5 on every site; the tutorial's free coordinates to two decimals (La z 0.004 becomes 0.0);
the owner's 20 line-segment background points, flat at 300 counts; scale 0.000005; the tutorial's cell
(5.5, 7.7, 5.5 Å). Free: the cell, scale, zero shift, U, V, W, X, the 20 background points, La x/z,
O1 x/z, O2 x/y/z and the Biso of La, Ti and O1 (39 parameters).

**The background.** The tutorial's automatic estimate is not capped in its number of points, so its
background follows the capillary and air scattering under the first peaks closely. The owner chose 20 points
(2026-10-22): ids and positions as he gave them, denser between 2° and 5°, each starting at 300 counts.

**The descent.** The project declares `_minimizer.descent fast_descent`. With the default descent the fit
stops at R<sub>wp</sub> 3.04 % and reduced χ² 0.64 with O1 x at 0.499, from these flat points and equally from
the owner's own fitted intensities; the fast descent (and the multistart one) reaches the tutorial's minimum.

## Differences from the tutorial

- The tutorial estimates its background automatically, first without and then with the model; here it
  starts flat.
- edi's X-ray scattering uses the it1992 form factors and the sasaki1989 dispersion corrections.
- No polarization correction is declared.

## Result from this start (local diagnostic)

From this start edi converges in 40 iterations (18 before the fast descent took its damping from
the predicted χ² drop, 2026-11-04) to R<sub>wp</sub> 1.64 % and reduced χ² 0.187, with
a 5.46218, b 7.73302, c 5.49022 Å, O1 x 0.5078 and scale 3.686 × 10⁻⁶. diffraction-lib's own tutorial
record reports R<sub>wp</sub> 1.51 %, reduced χ² 0.16, a 5.46225, b 7.73307, c 5.49024 Å, O1 x 0.50828
and scale 3.653 × 10⁻⁶.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: iterations 40 → 38.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone. Measured with `python
-m edi fit --report machine --verbosity full` linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 38 → 39.
No `reference` value moved.

**Re-pinned 2026-11-14.** Two crysta damping changes move the iteration count at the same minimum: a refused step now raises the damping to at least 1e-4 (crysta `763e1f16`, 39 → 42), and an accepted undamped step drops it back to its starting value (crysta `6cbe0e60`, 42 → 40). Measured with `python -m edi fit --report machine` linked against crysta `81b4f6db`, `OMP_NUM_THREADS=4`: iterations 39 → 40.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 39 | 39 |
| reduced χ² | 0.1867 | 0.146 |
| R<sub>wp</sub> | 1.64 % | 1.45 % |

A second fit from the result changes χ² by less than 0.03 %.

### Values of FullProf for the former model

`expected.json` keeps these values of FullProf under `references`, with their limits. They are compared with a fit of
the former example, kept unchanged in `tests/fixtures/projects/pd-xray-cwl_lam7o3-p021`. They belong to the former
model, with the Lorentzian width X free and Y at 0; the project now frees Y and holds X at 0.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| R<sub>wp</sub> | 0.017 | 0.00085 | 0.01643576 | 0.01453118 |
| La, B iso | 0.60779 | 0.02 | 0.6057607 | 0.8328388 |
| Ti, B iso | 0.3901316 | 0.027 | 0.3885192 | 0.5742618 |
| O1, B iso | 0.3079638 | 0.13 | 0.3116447 | 0.6641076 |
| cell c | 5.490181 | 0.00022 | 5.490221 | 5.490441 |

From the former start the present model ends at the same reduced χ² (0.146), so the model makes the difference, not
the start.

### Values of FullProf for the present model

FullProf fitted the model the project has now, Y free and X at 0, once at authoring time on 1 January 2027. The record is
`knowledge/fitting/fullprof/pd-xray-cwl_lam7o3-p021/present-model`. The limits are the former ones: two s.u. of edi's fit,
and 5 % for R<sub>wp</sub>.

| | FullProf, present model | FullProf, former model | Limit |
| --- | --- | --- | --- |
| R<sub>wp</sub> | 0.015 | 0.017 | 0.00075 |
| La, x | 0.4768752 | 0.4768346 | 0.0001663753 |
| La, z | 0.003901843 | 0.004245495 | 0.0006100971 |
| La, B iso | 0.8345339 | 0.60779 | 0.01735208 |
| Ti, B iso | 0.5753915 | 0.3901316 | 0.02414064 |
| O1, x | 0.5073105 | 0.5078776 | 0.002004231 |
| O1, z | 0.5709605 | 0.5695909 | 0.003319177 |
| O1, B iso | 0.6618215 | 0.3079638 | 0.1218518 |
| O2, x | 0.2225712 | 0.2239731 | 0.002878947 |
| O2, y | 0.03460735 | 0.03507022 | 0.001861562 |
| O2, z | 0.2760068 | 0.2765979 | 0.002706332 |
| cell a | 5.462159 | 5.462184 | 0.0002132972 |
| cell b | 7.732816 | 7.732942 | 0.0003255403 |
| cell c | 5.490402 | 5.490181 | 0.0001954353 |

The values of the former model stay under `references`, the coordinates and cell edges included.
