# pd-neut-cwl_cosio-d20_start-1 — provenance

crysta fitting case `cosio-d20-s1` under the CLI project id rule.

Copied **byte-identical** from crysta `origin/main` at `973b34bd92f01ba77f89b049a3e7e74d252b9db3`, path
`tests/fitting/cosio-d20-s1/` — the `project/` tree and `expected.json`, nothing else.

| object | git id at the source |
| --- | --- |
| `tests/fitting/cosio-d20-s1` (tree) | `940816e8ff8a6b9bbb63f51e43683d0b2f0e12ab` |
| `tests/fitting/cosio-d20-s1/project` (tree) | `f9a9b08128982e39295d2102ddd72dff15413471` |
| `tests/fitting/cosio-d20-s1/expected.json` (blob) | `0d6cedce69f8c0920574756ea1fd105d516280bc` |

The expected values keep the `kind` their source gave them: crysta-produced fit outputs are
**regression pins** — they gate drift, not correctness — and only values marked `reference` come
from outside every engine under test. The source case's own `PROVENANCE.md` in crysta says which
is which and why.

**Re-pinned.** The CW generation limit (a reflection contributes only if centred within the axis end plus
`cutoff_widths` × the width there, FullProf's rule) removed near-180° reflections that painted into the high-angle
data. Every regression pin that moved was re-pinned to the value measured by
`tools/checks/cli_projects.py` (edi) on crysta `9c1caaec`: reduced χ² +0.000829 and Rwp +3.72×10⁻⁶ in every
variant. No iteration count and no `reference` value moved. The git ids in the table above are the re-pinned
source's content ids (tree and blob ids survive crysta's squash merge; the copy stays byte-identical).

**Re-pinned by (the frozen generation limit).** Each fit now fixes the CW generation limit from its starting state, so
no reflection crosses it mid-fit. The moved regression pins shifted at the 8th significant digit or beyond and were
re-pinned to their machine-record values, measured through `python -m edi` on crysta `8b95cccc`; the copy stays
byte-identical to its crysta source, whose content ids are above.

**Minimizer declared.** diffraction-lib's
`_minimizer.type "lmfit (leastsq)"` became `_minimizer.type crysta` here and in the crysta source case
in the same change, because edi supports only crysta and warns on any other value. The copy stays byte-identical to its source, whose
new content ids are `tests/fitting/cosio-d20-s1` (tree) `5358c82901000596fc2316dc75ff557578e0c593` and `tests/fitting/cosio-d20-s1/project` (tree)
`7c5e4dc75f4cb6b520390aaa777e747fada472aa`; `expected.json` did not change.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: fast-descent iterations 14 → 13; fast-descent rwp
0.03937388847 → 0.03937389163.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: fast-descent reduced_chi_square 4.387839632 → 4.387840717; fast-descent
iterations 13 → 45; fast-descent rwp 0.03937389163 → 0.03937389334.


**Linear-snap variants removed, 2026-11-10.** crysta retired its two linear-snap descents: they stopped at a wrong
minimum on three examples. Their variants and pins went with them; the values above that name them are history.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; a refused step on a
magnetic moment is retried at the length a quadratic model of the residual predicts. Measured with `python -m edi fit
--report machine --verbosity full` linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: fast-descent
reduced_chi_square 4.387840717 → 4.387839645; fast-descent iterations 45 → 46; fast-descent rwp 0.03937389334 →
0.03937388853; multistart-prune iterations 1 → 53. No `reference` value moved.

**Re-pinned 2026-11-14.** When a fit accepts the undamped Gauss-Newton step on a chi-square plateau, crysta now drops the damping back to its starting value (crysta `6cbe0e60`); before, the damping raised during the plateau fell by a third per iteration and the next steps stayed tiny. Same minimum, chi-square and Rwp within their bounds. Measured with `python -m edi fit --report machine` linked against crysta `81b4f6db`, `OMP_NUM_THREADS=4`: fast-descent iterations 46 → 30; multistart-prune iterations 53 → 37.

**Renamed 2026-11-14.** The default descent is now called `fast_descent_and_ladder`, so the `multistart-prune` variant is now `fast-descent-and-ladder`. Same fit; no value moved.

**Renamed 2026-12-25.** The descent is now called `combined`, and so is the variant. Both descents now go on to a limit of the model instead of stopping short of it: 10 iterations with fast descent and 7
with combined, instead of 20 and 14.
