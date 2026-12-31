# Engine fit records

Run `python -m tests.fixtures.engine_fit_records.generate` in the pinned default
environment. The generator invokes the SDK's independent crysta CLI on its pristine
source corpus, with `--dry`; it never fits through edi or changes a project.

`joint-tail-default.json` is a parity regression pin for the TOF model that includes tails of
reflections outside the measured range. Before writing it, the generator checks every independently valued
FullProf reference in the corpus at its original bound. The receipt hashes the
complete external artifacts, expected table, historical transcript and input files.
The historical transcript remains unchanged for codec consumers. Live fit values,
uncertainties, bank metrics and persisted metrics use the current model's record;
their comparison tolerances are unchanged.

`joint-fast-default.json` records the same joint fit with today's default, fast descent; `generate
--joint-default` writes it after the same FullProf checks. The fit stops after six iterations, up to
0.022 uncertainties from the ladder's seventh, so a test of the default fit compares with this
record.

`cosio-default.json` records the fit of the Co2SiO4 project with its own settings; `generate
--cosio-default` writes it. `selector-current.json` holds the three ways of descent from the same
start at a chi-square tolerance of 1e-6; `python -m tests.fixtures.engine_fit_records.freeze_selector_records`
writes it. That script stops unless edi and the engine program give the same lines, the fit
converges, and chi-square and Rwp stay inside the bounds of the engine corpus. Both were renewed
when a step beyond a limit began to be taken up to the limit: the ladder, which used to stop at a
reduced chi-square of 75.6, now reaches the same 4.39 as the other two. Elapsed times are omitted.

`python -m tests.fixtures.engine_fit_records.generate --two-probe-default` writes
`joint-two-probe-default.json` only. It records the current default's four iterations
separately from the seven-iteration explicit ladder record, hashing that complete
previous record and checking every original FullProf bound. The shared default-fit
consumer uses only its iteration identity; the original full-value/uncertainty/metric
comparisons keep using the retained ladder/tail golden at their original bounds.
