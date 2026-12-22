# Analytic rank witnesses

The references here are linear algebra, independent of the fit implementation.
The existing polynomial-background fixture supplies measured observations with
unit errors and zero phase scale. Its coordinate is `u = (x - 40) / 40`.

| Case           | Design columns                                                 | Analytic null space              | Dropped directions              |
| -------------- | -------------------------------------------------------------- | -------------------------------- | ------------------------------- |
| exact          | `1, u`, with `u = 1`                                           | span of `(1, -1)`                | 1                               |
| near           | `1, u`, with `u = 1 + epsilon*t`                               | Numerically near the exact case  | Input to the implementation ADR |
| partial        | `1, u, u²`, with four observations at each of `u = -1/2, +1/2` | span of `(1, 0, -4)`             | 1                               |
| two_directions | `1, u, u²`, with `u = 1`                                       | span of `(1, -1, 0), (1, 0, -1)` | 2                               |

For the near case, `t = -4, ..., 4`, so `sum(t) = 0` and
`sum(t²) = 60`. Thus `JᵀJ = [[9, 9], [9, 9 + 60 epsilon²]]`,
and `kappa(J) ~ 2 sqrt(9/60) / epsilon`. The chosen `epsilon = 1e-9`
therefore gives `kappa(J) ~ 7.746e8`. These numbers come from this design,
not from any solver cutoff.

The rank cutoff and column-participation threshold are implementation ADR inputs.
Neither is discovered by inspecting production code.

For the determined control, `u = t/8` and
`y = 5 + 2u + [1, -2, 1, 0, 0, 0, 1, -2, 1]`.
The residual is orthogonal to both columns, its sum of squares is 12, and
`JᵀJ = diag(9, 60/64)`. With two free parameters and nine observations,
the closed-form covariance is `(12/7) (JᵀJ)⁻¹`.

In the partial case the residual is `[1, -1, -1, 1, 1, -1, -1, 1]`,
orthogonal to the constant and odd columns. The odd coefficient is identifiable
at its declared value of 2; only the constant and quadratic coefficients load
on the null direction.

## Catalogue regression pins

`catalogue_regression.json` is a regression reference, not a diffraction-accuracy
oracle. `capture_catalogue.py` records the complete committed example recipes
from edi `63a28d29b77d23d4704a4ec51424427e6ce009df` against SDK
`3f789efdac8f387097a312fd58c42d870d5645a0`. That SDK tree equals the
engine dev tree `c390352bd` before the rank-diagnostic change.

The generator checks the installed and linked SDK identities and rejects changed
product/example files. Every input byte is hashed. Each registered catalogue case
has separate native-engine and consumer pins: their existing parameter selections
can differ, as in the Taurine example. No recipe is altered to obtain a match.

The comparison bounds, relative `5e-9` and absolute `5e-10`, come from the
existing machine-record parity contract in `tests/fixtures/e05_t1/README.md`.
Determined-fit admission uses the frozen capture, never the candidate's new flags.

## Analysis projection across scan and recovery events

The transaction observer distinguishes the template coefficient and Start (3.75 and 2.5), the two
stored points (13 and 17, with Starts 5.5 and 6.25), the next published point (23, Start 11), a held
point edit (29), and a provisional iterate (31). The fixture generator authors these values. The
standalone fit is actually run on the near-collinear observations, and its own admitted result
supplies the comparison for later views of that file.

| State or event | Expected projection and retained record |
| --- | --- |
| Named standalone fit followed by a stop before a result write | Keep the fitted file, its Start, and its s.u. through reindex and completion. |
| First result of a partial reverse run | Retire the earlier standalone identity. Show the written row at its file, and template fallback at the file not yet visited. |
| Continue adds columns while the previous run record is on disk | Show the new row during live publication and completion. Reindexing cannot make the earlier standalone fit current again. |
| Reopen with unnamed provenance | An older single-fit record without a file, or neither a record nor a result table, permits fallback on the template dataset. Malformed provenance and a result table without a run record supply no such fallback. |
| Another app publishes a scan run record | Retire the earlier standalone identity and show the indexed rows. |
| Another app fits a different file without saving its template | The first app keeps the standalone fit paired with its own saved template and shows the other file's stored row. |
| Desktop or browser recovery before any scan row | Preserve both the template's fitted values and the name of the fitted file. Reopening assigns that fit to the same file. |
| A new stored row is indexed while the measured file cannot be read | Keep the last successfully drawn values during refusal. Draw the new row once the same generation can be read. |
| A provisional iterate followed by a worker error | Remove the provisional values and draw the accepted stored row, even with no change in result bytes. |
| Only a linked-bank row changes | Refresh the changed bank while preserving the main row and the first bank's values. |
| Only an extraction or count file is replaced or removed | Save and Continue see the changed file and preserve the new disk generation. A valid intensity replacement redraws the same point. |
| Held edit across refresh, Save and release | Keep the pending value with no fitted Start or s.u. |
| Immediate point edit, Undo and Redo | The edit clears the old fit cells before any requested rebuild. Undo restores those cells, and Redo shows the pending value. A shared pending start applies across points. |
| File B shows a pending start, fixed input, or fallback after file A's rank-deficient fit | The warning and rank advice remain with A. B's fitted cells use their own stored uncertainty. |

The source and lifetime expectations come from edi ADR-0026 and Reviews 12 and 13. The
observer supplies controlled result bytes at the worker publication boundary and calls the app's
ordinary read, history, completion and recovery paths.
