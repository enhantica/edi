# pd-neut-tof_ho2bacuo5-wish: provenance

This case is FullProf's own Ho<sub>2</sub>BaCuO<sub>5</sub> example, measured on WISH at ISIS at 1.5 K. edi opens it
from FullProf's control file and data, and the reference values are FullProf's refinement of the same files.

## Sources

- **Archive:** `Examples/FP_test.tgz` of the FullProf Suite (https://www.ill.eu/sites/fullprof/php/downloads.html),
  sha256 `454e9ef39c4f3151ff8efb0deebfca94c16aa68225d58ba43c47a4627a1ebf7c`, folder `Ho2BaCuO5/TOF/`. The files are
  credited to FullProf (J. Rodríguez-Carvajal, ILL) and copied unchanged into `fullprof/`:

| file | what it is | sha256 |
| --- | --- | --- |
| `Ho2BaCuO5_1p5K_modes.pcr` | FullProf's control file: both phases, four patterns, the refined state | `ca92625d945bba9f7ed23aa214808806016c94b0ae2765d02939c9ce2a654b37` |
| `44565-5_6raw.gss` | WISH bank pair 5/6, 2θ 152.83° | `2709cff7d6ed136358ab9492390da27249134168d3bb48eebd7d4485b58f273f` |
| `44565-4_7raw.gss` | WISH bank pair 4/7, 2θ 121.66° | `9bfadc37f3dc08ba76057a523c7b64415110c54473ebade58ed1f4c396a21946` |
| `44565-3_8raw.gss` | WISH bank pair 3/8, 2θ 90° | `db31000d43c81e2a6d8d8a2a2a7e70a6021aa7516d5d4f58584ad7e9d4fc4319` |
| `44565-2_9raw.gss` | WISH bank pair 2/9, 2θ 58.33° | `a7469795e4645ef93843bbc1e6de21f76e6b05b2baf101190590d0c98122b4fa` |
| `TOF_irf_LookUpTable.irf` | WISH instrument resolution, lookup table | `60f40070bb9ac5bb33cf035568f2b3b547190c565eba7b3775db5eafbffe76e0` |
| `TOF_irf_ShapePar.irf` | WISH instrument resolution, shape parameters | `148b718c514950b6d4839ae88977f663d98d3bb7529a30a4e4b53fb8f69c3641` |

- **Project:** `project/` is what edi writes when it opens the control file (`edi.Project.load` on the `.pcr`, then
  `save_as`). Three things were then set by hand: the project name, title and description in `project.edi`; each
  experiment's name after its bank pair (`wish_5_6`, `wish_4_7`, `wish_3_8`, `wish_2_9`, in the order of the `.pcr`);
  and each experiment's instrument (WISH, ISIS), dimensionality and polarisation. No physical value was changed.
- **Model:** the nuclear structure is described by the displacive symmetry modes of the parent group Pnma, and the
  magnetic order by the magnetic modes of the irreducible representations mY1 (k = (0, ½, 0)) and mGM4-, in the
  magnetic space group P2<sub>1</sub>'/c (P112<sub>1</sub>'/a in the setting of the `.pcr`). Ho<sub>2</sub>O<sub>3</sub>
  (Ia-3) is a small impurity phase.

## Reference values

FullProf 8.50 (Jun2026-ILL JRC) refined the control file as distributed. It reports 248 refined parameters and a
global χ² of 24.0. FullProf states the magnetic amplitudes in its own convention. A magnetic mode acts on eight sites
of the primitive magnetic cell, so edi's amplitude is FullProf's times √8, times the ratio of the fitted to the
parent lattice length along that mode's axis. The standard uncertainties convert the same way. FullProf holds four
amplitudes at zero (A7, A10, A11, A12); the project keeps them fixed.

| mode | FullProf name | FullProf | as edi states it | its uncertainty | edi fit |
| --- | --- | --- | --- | --- | --- |
| 1 | A1_mY1 | 0.5359(598) | 1.5155 | 0.1690 | 1.5171 |
| 2 | A2_mY1 | 5.0264(2992) | 14.2105 | 0.8460 | 14.2277 |
| 3 | A3_mY1 | −1.1253(751) | −3.1825 | 0.2125 | −3.1875 |
| 4 | A4_mY1 | 0.0526(419) | 0.1488 | 0.1184 | 0.1479 |
| 5 | A5_mY1 | −0.0346(215) | −0.0977 | 0.0609 | −0.1014 |
| 6 | A6_mY1 | 0.0608(345) | 0.1718 | 0.0976 | 0.1778 |
| 8 | A8_mY1 | −0.5843(434) | −1.6520 | 0.1227 | −1.6487 |
| 9 | A9_mY1 | 0.0667(355) | 0.1887 | 0.1003 | 0.1917 |
| 13 | A13_mGM4- | 2.4334(1478) | 6.8797 | 0.4177 | 6.8871 |
| 14 | A14_mGM4- | 1.9651(1182) | 5.5578 | 0.3343 | 5.5594 |
| 15 | A15_mGM4- | 0.9348(614) | 2.6428 | 0.1737 | 2.6475 |
| 16 | A16_mGM4- | −8.6984(4999) | −24.6011 | 1.4139 | −24.6119 |
| 17 | A17_mGM4- | −0.0285(232) | −0.0807 | 0.0656 | −0.0760 |
| 18 | A18_mGM4- | 0.4495(321) | 1.2712 | 0.0909 | 1.2763 |

## Expected values

`python -m edi fit project --dry --report machine --verbosity full` (edi `b33c0787`, crysta `72fc164a`) fits the four
patterns jointly with FullProf's 248 free parameters. From the shifted starting values in `index.md` it ends `done`
after 7 iterations, on 13 426 of the 16 319 points (the others are in FullProf's excluded regions), with reduced χ²
22.93 and Rwp 3.16 %. It takes about one minute.

`expected.json` uses FullProf's amplitudes as references, each within FullProf's own standard uncertainty, and
FullProf's count of free parameters. Every amplitude lands within 0.07 of that uncertainty. The iterations, the
fitted points, the reduced χ² and Rwp are regression pins of edi's own fit.

edi's reduced χ² and FullProf's global χ² are not the same quantity, so they are not compared. FullProf 8.50 also
evaluates the cylinder absorption of every pattern at the last pattern's angle, where edi uses each bank's own angle;
this moves the calculated profile of the high-angle banks by up to 2.7 % and is why the fit is compared on the
amplitudes, not on FullProf's calculated profile.

## Experiment and banks

The WISH experiment is stored in `project/experiments/wish.edi`. Its bank blocks are
`wish_2_9`, `wish_3_8`, `wish_4_7`, `wish_5_6`. Their block IDs still identify the bank-specific settings
and parameters in the analysis and fit results.
