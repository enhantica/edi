# Assistant integration source baseline

`baseline.json` freezes selected existing dev identities at
`e782d2d84a984c8d9df86e6e6c4df361baf89f2c` before the selective assistant port.
Each file digest is SHA-256 of `git show <source_commit>:<path>`, collected by the
independent tests lane on 2026-10-27. GUI and SDK values are the existing declared
pins in `cmake/EdiGuiBase.cmake` and `pixi.toml` at that same revision.

The exact-fraction ADR retains its original identity. The digest of the estimate's
header is kept here as history only: what it stood for, that the assistant uses the
app's own estimate, is checked in the sources, so the header can grow. The colour and scan-view ADRs follow their subsequent documented
feature changes. Assistant ADRs receive distinct identities. These are source-preservation gates, not numerical correctness or
native integration evidence. Other integration surfaces intentionally remain
adaptable and are checked through existing ordinary app behavior tests and new
native OFF/ON witnesses.

The resource gate checks the published skill index against actual shipped bytes.
Its expected-red baseline is the absent assistant skill bundle on unported dev;
the preservation cases are positive controls. It does not infer tool execution,
model intelligence, research entitlement or scientific success from prose.

The stamp codec freezes the prior dev geometry/calculation byte traversal and
peak field order. Its relation fixture binds declared `.edi` cell names directly
to native cell fields, with no call to the current naming producer. This finite
alias reference rejects unsupported non-cell targets rather than silently
omitting them; it does not claim a complete independent name catalogue. Current
native model field types and the opaque editor-record API remain shared inputs.

crysta removed the ABSCOR2 model member and its stamp slot. The visible freezer
projects only that one statement out of the original reference; it does not read
the current codec. `stamp_codec_retirement.json` records both generated digests
and the exact retired statement. The original source/slot-table hashes, all other
byte traversal, peak order, aliases, finite budgets and allocation controls stay
unchanged. No empty placeholder is inserted for a member that no longer exists.
Run `python tests/fixtures/assistant_dev_integration/freeze_stamp_codec.py --retire-abscor2`.
The receipt also retains the complete original frozen text, checked against its
fixed digest, so this projection remains reproducible without the unavailable
pre-port dev commit. Its provenance is the committed fixture at `a0a116e`; the
current production codec is never an input to the projection.

The pre-growth witness uses the unit carrier's existing ordinary new/new[]
instrumentation to observe input-sized row containers, source strings and alias
naming scratch, with an actual allocating positive control for each. It does not
define a process-wide allocator/RSS guarantee or require allocation-free refusal
diagnostics. Every observed fixture is prepared before instrumentation is armed.

The finite cell-name reference also preserves the original eligibility filter
from `e782d2d8:core/src/io.cpp:4363-4370`: dependent parameters are omitted by
`named_parameters`. Known cell-target validation and eligible source membership
are separate. The cubic silicon fixture intentionally contains an independent
length-a source and a dependent length-b target; the latter has no independent
source-value payload in the old relation encoding. Original raw failures are
retained; this restores a missing reference rule rather than rebasing to a new
producer's output.


`source_updates.json` records exact before/after source regression pins without
rewriting the original baseline. Run `update_source_identities.py` to reproduce
these values from the named committed sources, rather than the working tree.
The 26.19 release moves the GUI pin from the prior assistant-port pin
`10dc5828` to `e7e096ff` in `07fb53050`. ADR-0083 uses the shared
`CRYSTA_COMMIT` instead of individual platform tags. The current source receipt
is `1115e3c71` for `c7713c840`. The current ADR-0038 and ADR-0041 revisions
come from `ec5876097` and `34d58575a`. The fixture records full digests and sources and keeps the original
baseline values.
The parameterized node identities still use that baseline. ADR-0015 lists
ListView as a deliberate base overlay and ADR-0029 names ListViewParameter as
the supported cell.


Main CI run [41443178406](https://github.com/enhantica/edi/actions/runs/41443178406)
checked out `b176b5ab`. These assistant source gates do not exist at that commit,
so that run supplies neither a green nor a red verdict for these cases. The
adaptations follow the specific source changes above; they make no new runtime,
SDK compatibility, or numerical correctness claim.

The original `prechange_stamp_codec.inc` remains byte-identical historical data
(SHA-256 `8b300f35b31f9f5b9bf54a5af9e4e470255f8983817ef4f463b91d46707d7800`).
Run `freeze_stamp_codec.py --active-domain` to generate `active_stamp_codec.inc`
from that frozen snapshot. The first projection still removes one retired
absorption slot. `phase-stamp-codec.json` binds that exact intermediate and the
schema-six projection. The ten instrument slots use `instrument_profile`.
The four sample slots move from `peak.broad_gauss_size`,
`peak.broad_gauss_strain`, `peak.broad_lorentz_size` and
`peak.broad_lorentz_strain` to the linked phase as `microstructure.size_gauss`,
`microstructure.strain_gauss`, `microstructure.size_lorentz` and
`microstructure.strain_lorentz`. The encoder spells out their order and the
shape and coefficient rows, includes their row identities and covers optional
instrument Z. Both receipt stages preserve every byte outside their declared
edits. The active fixture never reads the current encoder. Native equality and
stale-publication controls exercise both absorption coefficients and all four
moved phase widths.
The source census treats the old include as hash-checked data and rejects direct
compilation of it. Legacy reader strings remain data rather than typed members.
