# pd-neut-cwl_lbco-hrpt_start-4 — provenance

crysta fitting case `lbco-hrpt-s4` under the CLI project id rule.

Copied **byte-identical** from crysta `origin/main` at `973b34bd92f01ba77f89b049a3e7e74d252b9db3`, path
`tests/fitting/lbco-hrpt-s4/` — the `project/` tree and `expected.json`, nothing else.

| object | git id at the source |
| --- | --- |
| `tests/fitting/lbco-hrpt-s4` (tree) | `a6c1dfe105a6f53a4951916aefd525be2bf0837a` |
| `tests/fitting/lbco-hrpt-s4/project` (tree) | `6b2f38daf8efdcccc79488d694e94fd9e84068be` |
| `tests/fitting/lbco-hrpt-s4/expected.json` (blob) | `b72cce960a0e49bdf80b1c715f08de366bfae447` |

The expected values keep the `kind` their source gave them: crysta-produced fit outputs are
**regression pins** — they gate drift, not correctness — and only values marked `reference` come
from outside every engine under test. The source case's own `PROVENANCE.md` in crysta says which
is which and why.

**Minimizer declared.** diffraction-lib's
`_minimizer.type "lmfit (leastsq)"` became `_minimizer.type crysta` here and in the crysta source case
in the same change, because edi supports only crysta and warns on any other value. The copy stays byte-identical to its source, whose
new content ids are `tests/fitting/lbco-hrpt-s4` (tree) `13faadd66ec255fa30ebb611dcb63546720bf905` and `tests/fitting/lbco-hrpt-s4/project` (tree)
`25f762a7cf74aaecd5aa912b0fa963364e9020cd`; `expected.json` did not change.

**Re-pinned 2026-11-04.** The project declares the Shift/s.u. stop rule (`_minimizer.stop_rule shift_su`, 0.1; the χ²
change still ends a fit when it passes first), as every example does. Pins retaken with `python -m edi fit --report
machine` linked against crysta `609586d9`, `OMP_NUM_THREADS=1`: ladder reduced_chi_square 1.297269332 → 1.297275389;
ladder iterations 9 → 7; ladder rwp 0.07229128414 → 0.07229145291; fast-descent rwp 0.07229128412 → 0.07229128849;
linear snap (retired) reduced_chi_square 1.297269339 → 1.297270929; linear snap (retired) iterations 7 → 6;
linear snap (retired) rwp 0.07229128433 → 0.07229132862; guarded linear snap (retired) reduced_chi_square
1.297269339 → 1.297270929; guarded linear snap (retired) iterations 7 → 6; guarded linear snap (retired) rwp
0.07229128433 → 0.07229132862.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: ladder reduced_chi_square 1.297275389 → 1.297269332; ladder iterations 7
→ 9; ladder rwp 0.07229145291 → 0.07229128414; fast-descent iterations 9 → 10; fast-descent rwp 0.07229128849 →
0.07229128492; linear snap (retired) reduced_chi_square 1.297270929 → 1.297269331; linear snap (retired)
iterations 6 → 8; linear snap (retired) rwp 0.07229132862 → 0.07229128411; guarded linear snap (retired)
reduced_chi_square 1.297270929 → 1.297269331; guarded linear snap (retired) iterations 6 → 8;
guarded linear snap (retired) rwp 0.07229132862 → 0.07229128411.

**Linear-snap variants removed, 2026-11-10.** crysta retired its two linear-snap descents: they stopped at a wrong
minimum on three examples. Their variants and pins went with them; the values above that name them are history.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone. Measured with `python
-m edi fit --report machine --verbosity full` linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: multistart-prune
iterations 1 → 6. No `reference` value moved.

**Renamed 2026-11-14.** The default descent is now called `fast_descent_and_ladder`, so the `multistart-prune` variant is now `fast-descent-and-ladder`. Same fit; no value moved.

**Renamed 2026-12-25.** The descent is now called `combined`, and so is the variant. Same fit; no value moved.

**La and Ba share one B, 2026-12-25.** The two atoms share one site, so the pattern gives only their common B; both
were free, and their uncertainties ran to 37 and 60 Å². The project now holds the constraint `biso_Ba = biso_La`, as
`pd-neut-cwl_lbco-hrpt` does, and has one free parameter less. A saved fit opens with the reduced χ² it was saved
with. The project is no longer byte-identical to its crysta source case. Pins retaken with `python
tools/checks/cli_projects.py`: ladder reduced_chi_square 1.29738403 → 1.296849414; ladder iterations 6 → 5; ladder rwp
0.07229447988 → 0.0722913082; fast-descent reduced_chi_square 1.297269332 → 1.296849549; fast-descent iterations 9 →
5; fast-descent rwp 0.07229128849 → 0.07229131196; combined reduced_chi_square 1.29738403 → 1.296849414; combined
iterations 3 → 2; combined rwp 0.07229447988 → 0.0722913082.
