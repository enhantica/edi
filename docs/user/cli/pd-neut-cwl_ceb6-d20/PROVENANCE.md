# pd-neut-cwl_ceb6-d20: provenance

CeB₆ in its low-temperature antiferromagnetic phase, with the propagation vectors (¼, ¼, 0) and (¼, ¼, ½) of the
cubic cell, against a D20 (ILL) difference pattern that holds only the magnetic peaks.

## Sources

- **Data and model:** FullProf's example `cedif4rf` (`FP_tests/cedif4rf.dat` and `FP_tests/cedif4rf.pcr` of
  `Examples/FullProf_Examples_testing.zip`, FullProf Suite, sha256 of the archive
  `216733ccbf01cdf56e5624f94689a92a10d38af40691f01304e6f884d1c17c4b`), copied unchanged to `data/`:
  `cedif4rf.dat` sha256 `035bf56884e24f2de8fde66b16dbdccbdcc888c5b8b30959185fbb62034fa12c` and `cedif4rf.pcr`
  sha256 `5bfe3b7e491a4ab29ef11e94136a8b0ad51166a65765ac7fa1693963469ecafc`. The data are D20 (ILL) patterns of
  Ce¹¹B₆ at 0.06 K and 3.8 K, subtracted (run 61900, 2001, as the file's header records), with wavelength 2.4209 Å.
  Licence not recorded.
- **Built, not copied:** `tools/cli_projects/build_ceb6_d20.py` writes the project. It reads from the `.pcr` the
  wavelength, the zero shift, U, V and W, the asymmetry, the cylinder absorption μR, the cubic cell, the scale, the
  17 background points and the excluded regions, and takes every point of the `.dat`. It writes the parent, Pm-3m
  with Ce at 1a and B at 6f (x = 0.1993), both with zero scattering length because the nuclear peaks cancel in the
  difference, and runs edi's magnetic search on it with the two propagation vectors. Of the candidates it adds BNS
  55.360 P_abam in the 4a × 4b × 2c cell, the second of the group's four embeddings, whose two cerium orbits carry
  moments of the form (−My, My, 0). The two symmetry-mode amplitudes are refined. The
  moment components follow the mode matrix, including Mx = −My.
- **Form factor:** Ce³⁺ ⟨j0⟩ from crysta's table (P. J. Brown's coefficients). FullProf's `.pcr` gives its own
  tabulated curve, `JCE3`, which is up to 1.6 % lower over the angles fitted here. Refitting this project with a
  ⟨j0⟩ fitted to that table (to 6e-5, given through `_atom_type_scat.neutron_magnetic_j0_*`) changes Rwp from 3.95 %
  to 3.98 % and each moment by less than 0.002 μB.

## The profile

FullProf's `.pcr` uses a Thompson-Cox-Hastings pseudo-Voigt with Bérar-Baldinozzi asymmetry (`Npr` 7), a pair edi
does not carry. The project uses the pseudo-Voigt with Bérar-Baldinozzi asymmetry (FullProf's `Npr` 5): FullProf's
U, V and W, the mixing η free from 0.3, and FullProf's asymmetry P1 = 0.12733 and P2 = 0.02564 carried to the
coefficients as `(−P1 − 3·P2, −P2, −P3 − 3·P4, −P4)`, as in `pd-neut-cwl_pbso4_beba-asymmetry`, with the limit
80°. The reference is FullProf's own fit with that profile (below).

## The start and the scale

The two free amplitudes start at −0.2√8 μB, yielding My = 0.2 μB on each orbit. The fit also frees η
from 0.3 because the `.pcr`'s fixed Lorentzian width belongs to the other profile. Everything else is fixed at the
`.pcr`'s values.

In a difference pattern only magnetic peaks remain, so the scale and the moment size cannot both be fitted. The scale
is FullProf's, 32.501, divided by 32² = 1024 (0.0317392578125): FullProf scales per cubic cell and edi per magnetic
cell, which holds 32 of them. With it, the moments are absolute.

## The reference

`fullprof/fit.pcr` is `data/cedif4rf.pcr` with `Npr` 5 on the global and the phase line, the Lorentzian width Y set
to 0, η (`Shape1`) started at 0.3 and refined (code 31), and the refined-parameter count 3; nothing else changed.
`fullprof/fit.sum` and `fullprof/fit.out` are FullProf.2k 8.50's output (`fp2k` sha256
`ef0905f7b4a5b1f8d4ab3ee3eb0d79addb880db2fe7ee25a057fb67a35fcb9d6`, `printf 'cedif4rf\n\n' | fp2k` in a folder with
the `.pcr` and `data/cedif4rf.dat`), run once at authoring time on 7 December 2026; no gate runs FullProf. It
converges in 3 cycles. FullProf ends by asking whether to continue and stops at the end of its input; that is after
its output is complete.

FullProf describes the order by four Fourier waves: the pair k₁, −k₁ on CeA with amplitudes (Rx, −Rx, 0) and the pair
k₂, −k₂ on CeB with (Rx, −Rx, 0) and phases ±¼. Expanded over the 4a × 4b × 2c cell (FullProf manual eqs. 3.48–3.53,
where these coefficients carry a factor ½), each cerium moment is (±Rx, ∓Rx, 0) in Bohr magnetons, so FullProf's Rx
maps to My on each representative orbit. CeB is edi's Ce_1 (mode 2), and CeA is Ce_2 (mode 1). The mode
coefficients are −√8 times these representative My components.

| quantity | kind | value | source |
| --- | --- | --- | --- |
| My of Ce_1 | reference | 0.383 ± 0.004 μB | `fit.sum`, CeB1 Rx |
| My of Ce_2 | reference | 0.302 ± 0.004 μB | `fit.sum`, CeA1 Rx |
| η | reference | 0.36018 ± 0.05708 | `fit.sum`, Eta(p-v) |
| Rwp | reference | 3.97 %, within 5 % of it | `fit.sum` |
| `n_free` | reference | 3 | both programs' declarations |
| `n_points_fitted` | regression pin | 533 | local amplitude replay |

The crysta CLI amplitude replay gives Rwp 3.950% and reduced χ² 2.387. The refined amplitudes
are −0.8503(116) μB for mode 1 and −1.0763(137) μB for mode 2, yielding My = 0.3804 and 0.3006 μB
on Ce_1 and Ce_2, respectively. FullProf gives Rwp 3.97% and reduced χ² 2.41. FullProf reports
`N-P+C` 526 with 3 free parameters, so 529 points. The amplitude replay fits all 533 points
outside the excluded regions.

The replay command was `crysta fit <case project> --verbosity full --stream` using the two
stored amplitudes and the fixed scale. The checked quantities in `expected.json` are the two amplitudes, η, Rwp,
the number of fitted points and the number of free parameters.

## Files (sha256)

- `data/cedif4rf.dat` `035bf56884e24f2de8fde66b16dbdccbdcc888c5b8b30959185fbb62034fa12c`
- `data/cedif4rf.pcr` `5bfe3b7e491a4ab29ef11e94136a8b0ad51166a65765ac7fa1693963469ecafc`
- `fullprof/fit.pcr` `d4ff5c067e38b3deced74dde869e73cf2fc9857d0191b439b3d7b0fbef48d2d5`
- `fullprof/fit.sum` `1bf0269f1db30183a9375b4c6e5c5841a0bb9e23c911ba0840658d4ebc89cefd`
- `fullprof/fit.out` `c4ee8367ed7f7dcbe3a3c5f01846b46c5e8349a6e3a10121755f58231efe2461`

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 3 | 7 |
| reduced χ² | 2.387 | 2.399 |
| R<sub>wp</sub> | 3.95 % | 3.94 % |

A second fit from the result changes χ² by less than 0.03 %.
