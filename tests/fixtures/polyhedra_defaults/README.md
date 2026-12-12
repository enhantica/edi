# Polyhedra default fixtures

Published structures whose drawn coordination polyhedra are fixed by the literature, used to check
which atoms the structure view picks as polyhedron centres by default.

| File | Structure | Source | Polyhedra in the literature |
| --- | --- | --- | --- |
| `zircon.edi` | ZrSiO4, I 41/a m d, origin 2 | Robinson, Gibbs and Ribbe, Am. Mineral. 56 (1971) 782 | SiO4 tetrahedra; Zr eight-coordinated |
| `srtio3.edi` | SrTiO3, P m -3 m | cubic perovskite, a = 3.905 Å | TiO6 octahedra; Sr twelve-coordinated, drawn as spheres |
| `caf2.edi` | CaF2, F m -3 m | fluorite, a = 5.4626 Å | CaF8 cubes; no cation with four to six neighbours |

Co2SiO4 olivine is read from `tests/fixtures/magnetic_pnma/magnetic.edi` (CoO6 octahedra on both Co
sites, SiO4 tetrahedra).

Ho2BaNiO5 is read from the D1B tutorial project in `docs/user/cli/pd-neut-cwl_ho2banio5-d1b`
(NiO6 octahedra; Ho seven-coordinated, Ba ten-coordinated).

Coordination numbers by the default bond rule (`min_bond_distance_cutoff ≤ d ≤ min(r_i + r_j + 0.25,
1.3 · min(nn_i, nn_j))`, covalent radii from crysta's table), counted by hand from these coordinates:

| Structure | Cation neighbours (O or F) |
| --- | --- |
| Ho2BaNiO5 | Ni 2 (1.877 Å; the four 2.190 Å Ni–O lie above r_Ni + r_O + 0.25 = 2.15 Å), Ho 7, Ba 0 |
| ZrSiO4 | Si 4 (1.622 Å), Zr 0 (2.13 Å lies above 1.3 · 1.622 Å) |
| SrTiO3 | Ti 6 (1.952 Å), Sr 0 (2.761 Å lies above 1.3 · 1.952 Å) |
| CaF2 | Ca 8 (2.365 Å) |

Polyhedron coordination counts the first shell by a wider rule: the anions within 1.3 times the
cation's nearest cation–anion distance, with no radius-sum cap. Counted by hand from these coordinates:

| Structure | First shell (O or F) | Default centres |
| --- | --- | --- |
| Ho2BaNiO5 | Ni 6 (1.877, 2.190 Å), Ho 7 (2.220–2.415 Å), Ba 10 (2.865–2.919 Å) | Ni |
| ZrSiO4 | Si 4 (1.622 Å), Zr 8 (2.130, 2.269 Å) | Si |
| SrTiO3 | Ti 6 (1.952 Å), Sr 12 (2.761 Å) | Ti |
| CaF2 | Ca 8 (2.365 Å) | Ca, as the lowest-coordinated cation |
| Co2SiO4 | Co1 6 (2.070–2.167 Å), Co2 6 (2.034–2.277 Å), Si 4 (1.653 Å) | Co, Si |

In each case the next anion lies at least 0.8 Å beyond the shell.
