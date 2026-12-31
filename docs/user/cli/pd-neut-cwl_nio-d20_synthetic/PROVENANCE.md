# pd-neut-cwl_nio-d20_synthetic: provenance

This case holds a **simulated** pattern, not a measurement. edi calculated it from the model below and counting noise
was added, so the fit can be checked against the values the pattern came from.

## Sources

- **Data:** simulated, in the `_data` loop of `project/experiments/d20.edi` (1401 points, sha256 of the file as
  written `3af147f8abc444a3ba6cd79b6c86553adb48c7df784dd3bddd1c27b2712f23b2`), licence BSD-3-Clause as the rest of
  edi. `tools/cli_projects/build_nio_d20_synthetic.py` writes the whole project: it calculates the generating model
  below with `python -m edi calc` (crysta `98b5fbb0`), draws Poisson counts from the calculated intensity with
  NumPy's `default_rng(20261201)`, and gives each point the square root of its counts as its uncertainty. Running it
  again writes the same file.
- **Model:** the magnetic structure of NiO as MAGNDATA entry 1.6 describes it (Bilbao Crystallographic Server,
  https://www.cryst.ehu.eus/magndata/, cited as S. V. Gallego et al., J. Appl. Cryst. 49 (2016) 1750–1776,
  doi:10.1107/S1600576716012863), from E. Ressouche, N. Kernavanois, L.-P. Regnault and J.-Y. Henry, Physica B
  385–386 (2006) 394, doi:10.1016/j.physb.2006.05.082. The structure file is written for edi from those published
  values; the MAGNDATA file itself is not copied. The parent group is Fm-3m (225) with a = 4.175 Å; the magnetic cell
  is 2a × 2b × 2c (a = 8.35 Å) with k = (½, ½, ½), and the magnetic space group is C_c2/c (BNS 15.90), a Type IV
  group: 16 of its 32 centring translations reverse time. Ni sits at (0, 0, 0) and O at (¾, ½, 0). The moment follows
  the published direction (1, 1, −2), on the symmetry form (My, My, Mz). MAGNDATA gives the direction with an
  arbitrary length; the length used here, 1.91 μB, is chosen for the simulation, close to the values reported for
  NiO.
- **Form factor:** Ni²⁺ in the dipole approximation with the ⟨j2⟩ term at 0, so ⟨j0⟩ alone.

## Generating values

| quantity | value |
| --- | --- |
| instrument | D20 (ILL) as a constant-wavelength neutron powder diffractometer, wavelength 1.87 Å, 2θ zero 0 |
| 2θ range | 10° to 150° in steps of 0.1° |
| profile | Thompson-Cox-Hastings pseudo-Voigt: U 0.27, V −0.59, W 0.41, X 0, Y 0.02, cut-off 8 FWHM |
| background | flat, 300 counts (two line-segment points at 10° and 150°) |
| scale | 0.1 |
| cell | a = b = c = 8.35 Å |
| displacements | Biso Ni 0.3 Å², O 0.4 Å² |
| Ni moment | (0.78, 0.78, −1.56) μB, size 1.911 μB |

## The start

The project starts with three groups of values moved away from the generating ones, and only those are free: the
scale at 0.07, the Ni moment at (0.5, 0.5, −1.0) μB (the same direction, 1.225 μB), and the Gaussian width W at 0.6.
W cannot start lower than about 0.33, because with U 0.27 and V −0.59 the Gaussian variance would turn negative near
2θ = 95°. The constraint `moment_z = -2 * moment_y` holds the direction of the moment. Everything else is fixed at its generating
value.

## Expected values

`python -m edi fit --report machine` on a copy of the project (edi `f3322f55` with this case, crysta `98b5fbb0`)
ended `done` after 4 iterations with reduced χ² 1.0494, with both moment components free. Since 25 December 2026 a
constraint holds the direction of the moment: the powder pattern hardly tells it, the uncertainties of the two
components ran to 28 μB, and a saved project opened with reduced χ² 2.69. The fit now ends after 5 iterations with
reduced χ² 1.0482 and Rwp 5.04 %, and a saved project opens with 1.0482:

| parameter | generating | start | fitted |
| --- | --- | --- | --- |
| scale | 0.1 | 0.07 | 0.09983(28) |
| W | 0.41 | 0.6 | 0.4093(7) |
| Ni My (= Mx), μB | 0.78 | 0.5 | 0.7770(56) |
| Ni Mz (= −2 My), μB | −1.56 | −1.0 | −1.554(12) |
| Ni moment size, μB | 1.911 | 1.225 | 1.903(14) |

`expected.json` uses the generating values as the references, each within two of edi's standard uncertainties, with
the three free parameters. The iterations and reduced χ² are regression pins of edi's own fit.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 3 | 3 |
| reduced χ² | 1.048 | 1.048 |
| R<sub>wp</sub> | 5.04 % | 5.04 % |

A second fit from the result changes χ² by less than 0.03 %.
