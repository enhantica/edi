# pd-neut-tof_ncaf-wish-3bank_start-5 — provenance

crysta fitting case `ncaf-wish-3bank-s5` under the CLI project id rule.

Copied **byte-identical** from crysta `origin/main` at `973b34bd92f01ba77f89b049a3e7e74d252b9db3`, path
`tests/fitting/ncaf-wish-3bank-s5/` — the `project/` tree and `expected.json`, nothing else.

| object | git id at the source |
| --- | --- |
| `tests/fitting/ncaf-wish-3bank-s5` (tree) | `601eb125715722d9efcbc2a54dfe3e8e00c019b5` |
| `tests/fitting/ncaf-wish-3bank-s5/project` (tree) | `c03a7e73566b44e925867507bb7490131e7e2c59` |
| `tests/fitting/ncaf-wish-3bank-s5/expected.json` (blob) | `8844e493fd370128f8c163f0c95751fd03f49783` |

The expected values keep the `kind` their source gave them: crysta-produced fit outputs are
**regression pins** — they gate drift, not correctness — and only values marked `reference` come
from outside every engine under test. The source case's own `PROVENANCE.md` in crysta says which
is which and why.

**Follower free flags removed.** Al1, Na1 and F3 sit on `x,x,x`, where y and z follow x, and the structure flagged all
three axes free. A free flag on a dependent is ignored with a warning and saved bare, so every load warned about the
two follower flags; the structure now flags x alone. The free set is unchanged and the project still reproduces its
pins (`tools/checks/cli_projects.py --project`).

## Pins re-taken with crysta build-3fcc7925

crysta build-3fcc7925 adds the tails of time-of-flight reflections centred just outside the measured range, and
resumes a descent whose final polish shows it had not converged. Both move this fit, so its regression pins were
re-taken from `python -m edi fit` with that build. Reference values are unchanged.

| run | quantity | before | after |
| --- | --- | --- | --- |
| ladder | `reduced_chi_square` | 14.12339787 | 14.13451059 |
| ladder | `rwp` | 0.07254201564 | 0.07257054915 |
| edi | `reduced_chi_square` | 14.12339787 | 14.13451059 |
| edi | `rwp` | 0.07254201564 | 0.07257054915 |

**Re-pinned 2026-11-11.** The default descent now runs fast descent and the ladder for three iterations each from the
start and continues with the one at the lower χ². Measured with `python -m edi fit --report machine --verbosity full`
linked against crysta `edab5435`, `OMP_NUM_THREADS=4`: edi iterations 7 → 4; edi rwp 0.07257054915 → 0.07257054917. No
`reference` value moved. The `edi` block's `iterations` was labelled `reference`, but its source is crysta's own CLI
output at its default settings, so it is a regression pin; both surfaces now give 4.

## Experiment and banks

The WISH experiment is stored in `project/experiments/wish.edi`. Its bank blocks are
`wish_2_9`, `wish_4_7`, `wish_5_6`. Their block IDs still identify the bank-specific settings
and parameters in the analysis and fit results.
