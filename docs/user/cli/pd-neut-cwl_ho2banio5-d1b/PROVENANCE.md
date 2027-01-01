# Ho₂BaNiO₅ on D1B

## Sources

The measured pattern and control file come from `FP_tests/hobk.dat` and `FP_tests/hob_mk_bas.pcr` in
FullProf's `FullProf_Examples_testing.zip` (SHA-256 `216733ccbf01cdf56e5624f94689a92a10d38af40691f01304e6f884d1c17c4b`).
The control file identifies the sample temperature as 1.42 K and the wavelength as 2.524 Å.
The original neutron study describes the low-temperature Ho and Ni order.
[Magnetic structure of Ho₂BaNiO₅](https://doi.org/10.1016/0038-1098(93)90306-8),
[FullProf manual and example list](https://www.psi.ch/sites/default/files/import/lns-diffraction/MacEN/fullprof-manual.pdf).

- `data/hob_mk_bas.pcr` `20b1c08ddab021c6bb9ae0f5a9ca31b606047988ead9bb0dde5cf0e2b4ce1648`
- `data/hobk.dat` `6f961a4c06d5743d93bdd7539a31acaaeb4c322c1f4313babbac812fe839d416`

## Model and starting values

`tools/cli_projects/build_ho2banio5_d1b.py` imports the nuclear phase and measured pattern, adds the P_a2_1/c
child for the two propagation vectors, then sets the six magnetic mode amplitudes through edi's parameter handles.
The experiment uses the child for both nuclear and magnetic scattering. Its starting scale is the FullProf value
of 59.24050 divided by 4², since the child's cell contains four conventional Immm cells.
The example then starts the scale 15 % lower, the three background coefficients 10 % lower and U, V and W
40 % larger than these values, so that Fit visibly changes the pattern. The fit returns to the same minimum.

FullProf's arm 1 coefficients give the a and c components and its arm 2 coefficient gives the b component.
The mirror perpendicular to parent a exchanges the conjugate domains. In the chosen domain, the Ho representative
is `(-C1_arm1, C1_arm2, C2_arm1)` and the Ni representative is `(C1_arm1, -C1_arm2, -C2_arm1)`.
The six edi modes are in the order `(-My, Mx, Mz)` for each site. Their normalization multiplies the Ho representative
components by √8 and the Ni components by 2. The Ho³⁺ dipole form factor uses ⟨j₀⟩ + 0.6⟨j₂⟩
(the free-ion Landé factor is 5/4), and Ni²⁺ uses ⟨j₀⟩.

The candidate comparison started each child from the FullProf Fourier field projected onto its mode basis.
The fit held the candidate cell and coordinates fixed. Four candidates represent the field in the chosen
or a mirror-related domain. The second P_S-1 embedding in the table has a finite starting field mismatch
(2.222 μB maximum across the orbits), since it imposes a different sign pattern.

| BNS | Embedding | Magnetic modes | Dry-fit Rwp |
| --- | ---: | ---: | ---: |
| 14.80 P_a2_1/c | 2 | 6 | 5.493% |
| 2.7 P_S-1 | 2 | 12 | 5.495% |
| 2.7 P_S-1 | 3 | 9 | 5.498% |
| 4.10 P_a2_1 | 1 | 9 | 5.493% |
| 7.27 P_ac | 1 | 9 | 5.493% |

The dry fits use edi and crysta SDK `553225746` with `python -m edi fit <candidate> --dry --report machine`.
P_a2_1/c represents the FullProf field with six modes and gives the same residual at the shown precision as the
lower-symmetry alternatives with their additional modes. Its fit is the example.

## FullProf and edi fits

The FullProf 8.50 run takes the unchanged files in `data/`. From a directory containing those files,
`printf 'hob_mk_bas\nhobk\n\n' | fp2k` produces `fit.pcr` (refined values), `fit.out` and `fit.sum`, filed here
under `fullprof/`. The executable SHA-256 is `ef0905f7b4a5b1f8d4ab3ee3eb0d79addb880db2fe7ee25a057fb67a35fcb9d6`.
The run reaches its 15-cycle limit. It reports Rwp 5.52% and reduced χ² 46.8 for all 400 points with 22 free
parameters. The catalogue command `python -m edi fit docs/user/cli/pd-neut-cwl_ho2banio5-d1b/project --dry
--verbosity full --report machine` gives Rwp 5.49% and reduced χ² 45.62 for 400 points and 16 free
parameters. It holds the cell and coordinates and frees a Ba displacement parameter where FullProf
refines a common temperature factor. The FullProf profile in the fit-quality comparison is the numeric
point block of `hob_mk_bas_01.plt` from the same command, with the columns separated by tabs.

| Mode | FullProf coefficient ± s.u. (μB) | FullProf in edi's mode basis ± s.u. (μB) | edi amplitude ± s.u. (μB) |
| --- | ---: | ---: | ---: |
| 1, Ho arm 2 C1 | 0.0927 ± 0.9106 | −0.2623 ± 2.5757 | 0.4936 ± 6.2957 |
| 2, Ho arm 1 C1 | 0.1554 ± 0.0829 | −0.4394 ± 0.2346 | −0.3665 ± 0.2073 |
| 3, Ho arm 1 C2 | 9.0194 ± 0.0738 | 25.5108 ± 0.2089 | 25.4465 ± 0.1921 |
| 4, Ni arm 2 C1 | −0.5025 ± 1.2563 | −1.0050 ± 2.5125 | −0.0989 ± 7.4885 |
| 5, Ni arm 1 C1 | 0.5129 ± 0.1828 | 1.0258 ± 0.3656 | 1.1372 ± 0.2757 |
| 6, Ni arm 1 C2 | −1.3212 ± 0.0915 | 2.6424 ± 0.1830 | 2.5643 ± 0.1781 |

The FullProf coefficients and uncertainties are from the final parameter list in `fullprof/fit.out`.
The edi column comes from the machine record above. All six differences fall within one FullProf standard
uncertainty after conversion. The two arm 2 components have uncertainties that include zero in both fits.
FullProf's fitted scale is 59.4183 ± 1.2995, or 3.7136 ± 0.0812 on the child-cell basis.
The edi scale is 3.6987 ± 0.0417.

Holding modes 1 and 4 at zero gives Rwp 5.49% and reduced χ² 45.37 in a single-arm refit of the same
pattern in the same supercell. The tutorial repeats this comparison. The powder data give little leverage on
the b components.

`expected.json` uses the converted FullProf amplitudes and their standard uncertainties, the converted scale,
and FullProf's Rwp as external targets. The free count and reduced χ² pin this particular edi fit.

## File hashes (SHA-256)

- `fullprof/fit.pcr` `9a4f8f128dd48a3c1446237fff2cf3beae3ea7d831f728263faf867803c5ed90`
- `fullprof/fit.out` `6c7a0e2236aa530add17eee4dbd3e613d993583887f3118e6f15c37d8b3286d7`
- `fullprof/fit.sum` `b707f4be575422ba68ad5eb365a6353ecf7fe01314ebe06dc7b7e43a4b94512f`

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 16 | 13 |
| reduced χ² | 45.61 | 45.78 |
| R<sub>wp</sub> | 5.49 % | 5.52 % |

A second fit from the result changes χ² by less than 0.03 %.

The mode amplitudes 1, 2 and 4 are fixed at 0: the pattern does not determine the two along b, and the one along a ended at two standard uncertainties.

### Values of FullProf for the former model

`expected.json` keeps these values of FullProf under `references`, with their limits. They are compared with a fit of
the former example, kept unchanged in `tests/fixtures/projects/pd-neut-cwl_ho2banio5-d1b`. They belong to the former
model, with all six mode amplitudes free.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| mode amplitude 1 | -0.2622873 | 2.6 | -0.01097181 | fixed |
| mode amplitude 2 | -0.4394368 | 0.23 | -0.3674985 | fixed |
| mode amplitude 4 | -1.00498 | 2.5 | -0.01093775 | fixed |
