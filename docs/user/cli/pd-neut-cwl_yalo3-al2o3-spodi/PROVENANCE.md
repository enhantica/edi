# pd-neut-cwl_yalo3-al2o3-spodi: provenance

Built by `tools/cli_projects/build_catalogue_projects.py` (`catalogue_cw_cases.py`).

## Sources

- **Data:** the SPODI (FRM II) 3 K pattern of `pd-neut-cwl_yap-spodi_3k`, read from its `_data` loop unchanged: the
  2959 points from 4.05° to 151.95° of diffraction-lib's dataset `meas-yap-spodi` (`data/measured/yap-spodi-3k.xye`
  in `easyscience/diffraction` at commit `3ec801667904578ea39f1a4f4aa941866543a669`, sha256 `b5ad23ef8155568e1d7aecb100f6f53bedc1fa3a9dcfaa0aa19aebccb3207e39`),
  licence BSD-3-Clause.
- **Model:** `pd-neut-cwl_yap-spodi_3k` and diffraction-lib's tutorial `refine-yap-3k` (develop `cb2cda7b`): YAlO3 in
  `P b n m` (the tutorial's `P n m a` in the `cab` setting, the same axes) and Al2O3 in `R -3 c`; one pseudo-Voigt with
  Bérar-Baldinozzi asymmetry shared by both phases, a constant mixing, the asymmetry limit 160°, cylinder absorption
  muR 0.0221, wavelength 1.54816 Å fixed, excluded regions 0-4° and 153.95-180°, the source project's 25 background
  positions.

## The start

- **Start:** zero shift 0; U, V, W and the mixing at one significant figure (0.04, -0.05, 0.1, 0.1), asymmetry 0;
  Biso 0.5 on every site; coordinates rounded to two decimals; cells rounded to two decimals; scales 30 and 0.2; a flat
  background at the level read off the pattern.
- **Free (56):** the source project's set: both cells, the free coordinates, every Biso, both scales, the zero shift,
  U, V, W, the mixing, the four asymmetry terms and the 25 background points.
- **Note:** the Al2O3 aluminium Biso ends slightly negative, as it does in the source project and in FullProf's fit of
  this pattern; the minor phase determines it poorly.
- **Left out:** the tutorial's automatic background estimate, its cryspy calculator and its bumps minimizer choice.

## The check against FullProf

FullProf and edi write the Bérar-Baldinozzi asymmetry in different forms, and no mapping of the four
coefficients makes them agree; crysta tracks this difference in the asymmetry convention as a known issue.
So `expected.json` compares the full model with FullProf's on R<sub>wp</sub>, within 5 %, and on the number
of free parameters only. Every other fitted value is compared on a second fit of both programs with the four
coefficients fixed at 0: the record's `asymmetry-off` variant against FullProf's fit in
`knowledge/fitting/fullprof/pd-neut-cwl_yalo3-al2o3-spodi/asymmetry-off/`.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: iterations 36 → 38; reduced_chi_square 9.731270484 → 9.731254057.

**Re-pinned 2026-11-09 to the CI build.** edi CI run 42607911778 (crysta `361b2b64`) stops this fit at 37 iterations
with reduced χ² 9.731261117 on both Linux and macOS: iterations 38 → 37; reduced_chi_square 9.731254057 → 9.731261117.
A local GCC build of the same sources stopped at 38; the fit ends on a Shift/s.u. knife edge that floating-point
contraction can move by one iteration, and the pin follows CI.

**χ² change, 2026-11-09.** Under Shift/s.u. this fit ends on a knife edge: the iteration count follows crysta's Jacobian
code path, which the machine selects (37 and 38 on CI hosts, 38 locally with SIMD, 39 on the scalar path), and no shift
tolerance moves it. The project therefore declares `_minimizer.stop_rule chi_square_change`, the one example that does,
under which every path stops at 36 iterations with reduced χ² 9.731270484: iterations 37 → 36; reduced_chi_square
9.731261117 → 9.731270484.

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: iterations 36 → 33; asymmetry-off iterations 18 → 16;
asymmetry-off reduced_chi_square 12.88691907 → 12.88658333. No `reference` value moved.

**Re-pinned 2026-11-14 (asymmetry-off).** A refused step now raises crysta's damping to at least 1e-4 (crysta `763e1f16`), so this variant's descent follows a different path and stops on the chi-square change two parts in 1e5 higher on the same shallow slope: continuing a fit from either end point reaches 12.88650. Measured with `python -m edi fit --report machine` linked against crysta `81b4f6db`, `OMP_NUM_THREADS=4`: iterations 16 → 10; reduced_chi_square 12.88658333 → 12.88670416. No `reference` value moved.

## New start, 2026-12-31

The project starts from new values, each kind of free parameter visibly away from its result. Where a section above gives
another start or result, the project's files and this section hold. One fit from each start, with the same program:

| | Before | Now |
| --- | --- | --- |
| free parameters | 56 | 52 |
| reduced χ² | 9.733 | 10.11 |
| R<sub>wp</sub> | 4.05 % | 4.08 % |

A second fit from the result changes χ² by less than 0.03 %.

Both B iso of Al₂O₃ are fixed at 0.1 Å²; free, that of Al1 went negative.

### Values of FullProf for the former model

`expected.json` keeps these values of FullProf under `references`, with their limits. They are compared with a fit of
the former example, kept unchanged in `tests/fixtures/projects/pd-neut-cwl_yalo3-al2o3-spodi`. They belong to the
former model, with both B iso of Al₂O₃ free and the range 4–153.95°; the project now fits 10–152°.

| | FullProf | Limit | edi, former model | edi, present model |
| --- | --- | --- | --- | --- |
| Al2O3 Al1, B iso | -0.1909912 | 0.57 | -0.3909742 | fixed |
| Al2O3 Al1, B iso (asymmetry-off) | -0.6711301 | 0.55 | -0.6978152 | fixed |
| Al2O3 O1, x (asymmetry-off) | 0.3614107 | 0.0067 | 0.3607077 | 0.310821 |
| Al2O3 O1, B iso (asymmetry-off) | 0.06312201 | 0.48 | 0.1626158 | fixed |
| Al2O3, cell a (asymmetry-off) | 4.756124 | 0.00081 | 4.756185 | 4.756999 |

These are FullProf's values from the start O1 x = 0.35, and the present fit need not meet them. For O1 x and cell a the
start matters, not the model: started at 0.35, the present model ends at x = 0.361, beside FullProf's value, with
reduced χ² 10.15; started at 0.33, as here, it ends at x = 0.306, where the published corundum structure has its
oxygen, with 10.11.
With the asymmetry off the order of the two χ² is reversed: 13.37 from 0.35 and 13.43 from 0.33.

### A published value for O1 x of Al₂O₃

The present fit is compared with x = 0.3063(4) from a neutron diffraction study of Al₂O₃ ceramics with ZrO₂:
X.-L. Wang, C. R. Hubbard, K. B. Alexander and P. F. Becher, *J. Am. Ceram. Soc.* **77**, 1569 (1994),
[doi:10.1111/j.1151-2916.1994.tb09758.x](https://doi.org/10.1111/j.1151-2916.1994.tb09758.x), read from [entry 1000059](https://www.crystallography.net/cod/1000059.html) of the Crystallography Open Database. The setting
is the same: `R -3 c` with hexagonal axes, Al at (0, 0, z) and O at (x, 0, 1/4). The limit, 0.0058, is twice the two
standard uncertainties added in squares, 0.0004 there and 0.0029 here. The entry names no temperature; x changes little
with it: 0.3064 at 300 K and 0.3070 at 2170 K ([9007634](https://www.crystallography.net/cod/9007634.html) and
[9007635](https://www.crystallography.net/cod/9007635.html), N. Ishizawa et al., *Acta Cryst.* **B36**, 228 (1980)).

The same entry has Al at z = 0.3520(3), and this fit ends at 0.335(4), almost five standard uncertainties away. The
minor phase is not determined well enough to take its structure from this pattern.

Cell a has no such check: no value for 3 K was at hand, and the wavelength held here sets the scale of every cell.
