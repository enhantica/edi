# ADR-0020 — The calculation worker and the publication transaction

**Amended 2026-11-13:** The multithread-only browser decision (2026-11-13, ADR-0023 §3) retires the shipped owner-thread browser executor. The owner-thread option remains for independent test hosts; production browser work uses the worker thread. Earlier serial-browser preference descriptions are historical.

- **Status:** Accepted
- **Date:** 2026-10-02
- **Implementation:** 🟡 Partially implemented — the worker, the transaction, the preview and the app's use of them
  are built; the fit on the worker (§9) and the app's Start fitting are built
- **Amended:** 2026-10-03 ([ADR-0023](0023-web-build.md)) — §1: built with `EDI_WORKER_OWNER_THREAD` (the
  single-thread WebAssembly build) the Worker starts no thread and runs each job on the owner thread, in its turn among the
  calls it posts there; every §1 guarantee holds, and the owner thread is busy while a job runs
- **Priority:** High
- **Forward constraint (binding on new features):** no app code calculates on the GUI thread, and nothing writes a
  calculation's result into the live project except `edi::publish`. Background work goes through `edi::work::Worker`;
  a result that is no longer the newest request is never shown.

## Context

The app calculated the pattern synchronously on the GUI thread after every edit (`ProjectViewModel::recalculate`).
Measured on 2026-10-02 at edi `4128c3bd`, one calculation takes 5 to 20 ms on a single-bank project, 48 to 66 ms on
a 50 000-point pattern and about 170 ms on the five-bank WISH project, so every slider move froze the window for
that long. The visualisation plan (2026-09-29) asks for a worker with a project snapshot, a request generation,
cancellation, rejection of stale results and publication on the GUI thread, and for a separate ordered stream that
a fit's iterations and result will use. The data contract's rule 07 asks for one transaction that publishes
everything a calculation produced, or nothing.

crysta has such a transaction for its own model. edi's model is separate, so edi needs the counterpart.
crysta's forward calculation has no cancel hook; only fits take one.

## Decision

### 1. Three Qt-free parts in the core

- **`edi::work::Worker`** (`edi/worker.hpp`): one worker thread. Jobs run one at a time in submission order. A job
  may emit deliveries and returns a final delivery; every delivery runs on the owner thread, exactly once, in order.
  A later submission never replaces, skips or reorders a job or a delivery. `cancel` only sets the job's token; a
  cancelled job still returns its final delivery. The destructor cancels every token, waits for the running job and
  delivers nothing afterwards. Deliveries reach the owner thread only through the `Post` function given at
  construction; in the app that is a queued invocation on the project view-model.
- **The transaction** (`edi/calculation.hpp`): `snapshot_for_work` copies the live project and records its stamps;
  `calculate` runs `Project::calculate()` on the copy, on any thread; `publish` compares every stamp with the live
  project and then writes every experiment's computed columns, residual and `_refln` and every structure's geometry,
  or writes nothing and answers `Superseded`. After `Published` the live project is in the state a direct
  `Project::calculate()` would have left, saved files included.
- **`edi::LivePreview`** (`edi/live_preview.hpp`): the preview protocol over the two.

### 2. Only the newest request publishes

Every edit is written to the live project at once and is a request. One calculation is in flight at a time; its
generation is the newest request's number when it is snapshotted. When its delivery runs, it publishes only if its
generation is still the newest request. Otherwise it is rejected: nothing is written and nothing is shown. A change
that is refused is not a request and wrote nothing (§8). After the last request exactly one publication follows,
for that request. A result
that the transaction refuses (a write that went round `LivePreview`) changes nothing, and one calculation of the
current state follows.

Between an admitted edit and the publication that serves it, the app keeps the last frame and says that it is one:
every experiment's pattern reports `stale`, and the chart's `current` is false, from the edit until the newest
request publishes. A rejected result does not clear it, and a refused edit does not set it.

The cost is stated, not hidden: when requests arrive faster than a calculation finishes, nothing publishes until they
stop. The owner kept this handling on 2026-10-02.

### 3. Thread ownership

The live project belongs to the owner thread. A job touches only its snapshot, which shares nothing mutable with
the live project. crysta is used from both threads with no global lock: each thread uses its own objects, which is
what crysta describes. crysta's type registries and edi's own peak-type table are not locked, so
`edi::register_peak_type` refuses while a `Worker` exists.

### 4. Cancellation is at checkpoints

A preview reads its token before the calculation and after it. A forward calculation in progress is not
interrupted. A fit reads the token between iterations, through crysta's `should_cancel`.

### 5. Latency is measured and guarded, never a limit

By the owner's decision of 2026-10-02 no latency value is an acceptance criterion. Every dataset is measured and
reported with the calculation's share, and a ratchet over committed medians, with a margin from measured run-to-run
noise, fails a later change that makes the chart slower. The measured tables are added here when the task closes.

### 6. The freshness encoding

`calculation_inputs` encodes the data arrays in bulk. Two encodings are equal exactly when every number has the same
bit pattern, as before; the encoding is compared in memory and never saved.

### 7. The calculation traces its own start and end

`edi::calculate` reports `Calculating` as its first act and `Calculated` as its last, through the snapshot's `trace`.
The two events are therefore inside whatever times the call, and a test's own clock around the calculation contains
the trace's interval. `LivePreview` no longer traces them around the call. A test seam that replaces the calculation
without running `edi::calculate` gets the pair when it returns.

The owner can count them: `LivePreview::Hooks::calculating` and `calculated` receive the same two events, for every
calculation the worker runs, a superseded one included. They are handed to the owner thread in the job's own ordered
stream (`work::Emit`), so each arrives in order and before that calculation's publication or rejection, and never after
the `LivePreview` is gone. The app announces them as `ProjectViewModel::calculationStarted` and `calculationFinished`.

### 8. An edit is one declared operation, and a refused one wrote nothing

`LivePreview::apply` takes an `edi::Edit` and nothing else. An `Edit` is made only by the named operations of
`edi/edit.hpp`; it cannot be made from a callable. The set is closed and in that one file.

No operation is a template. Each names the model's own types: an assignment, one of the model's plain fields (a flag,
recorded or plain, a number, a text, an optional integer, a text that records its writes) with a value of that field's
type; a recorded number has no assignment, so a parameter's value goes through its range check and a background point's
position through its own operation; a row operation, one of the model's collections (atom sites, background points and texture rows are added; those,
structures and experiments are removed) with a row of its own type. So the only code an `Edit` runs inside `apply` is
edi's and the standard library's: a value the caller converts is converted at the call, before the `Edit` exists, and a
row is copied by its model type's own copy. An id is written by a named operation that first refuses an item a
collection other than the model's own holds: a caller's keyed type derived from a model type would bring its own rename
rule (`KeyTraits`), which could write and then throw. Since the model's fields record their writes (ADR-0018), a
refusal must come before the write, never as a write undone: the texture axis checks the axis it would leave, and the
excluded regions check the row, before they write.

Each operation is all-or-nothing by its own stated rule:

- one assignment, which cannot fail, or whose field refuses before it writes (an id, refused by its collection);
- a validated setter, which checks first with the library's rule and message (`assign_value`, the analysis settings,
  the selectors, the renames);
- one collection mutator, which leaves the collection as it was when it refuses (ADR-0016 §2);
- several objects at once, checked whole and then added in one mutation (a batch of loaded experiments).

So an edit that is refused wrote nothing. The model, its write identities, its records, the request number and the
publication it holds are untouched because nothing touched them, and a calculation in flight still publishes. That
is the whole claim. The door has no rollback and makes no promise about one, and it makes no promise about a change
that is not an `Edit`, because none can be passed to it. An allocation failing inside an operation's write is outside
the claim.

The app's door (`ProjectEditor::apply`) takes the same type, so every app edit names its operation. An operation
the app needs and the set lacks is added to `edi/edit.hpp`, with the rule that makes it whole.

A generic rollback was built first and withdrawn (code reviews 1 to 3): `apply` took any callable, copied the
project before it and restored the copy when the callable threw. Three reviews in a row found a route it missed:
partial writes kept, the identity-bearing records not restored, rows moved between owners restored in an order that
refused. Undoing anything a callable might do to the whole object graph is a claim over every identity and
attachment the model has or will have. No caller in the product needs it: each app edit already was one core call.

### 9. A fit runs on the worker and writes the live project once, at its end

`edi::FitJob` (`edi/fit_job.hpp`) runs a fit as one job on the same worker:

- **The fit is the CLI's.** The job fits a snapshot of the project by its fitting mode, through the entry the CLI's fit
  takes (`edi.Analysis.fit`): `Project::fit` for `single`, `Project::fit_joint` for `joint`, `Project::fit_sequential`
  and `Project::fit_independent` for the scan modes. So the app's fit of a project and the CLI's fit of the same
  project are the same computation.
- **The stream is ordered and never dropped.** The preamble, each accepted iteration and the end are deliveries in the
  job's own stream (`work::Emit`), the end last. Nothing of the fit is delivered after its end, and a closed
  `FitJob` delivers nothing.
- **Joint fit work.** The worker sends stage changes and completed stage counts promptly and paces
  intermediate counts to one every 100 ms. The owner samples the same solver clock that stamps iterations
  and supplies the recorded time (ADR-0045). The clock freezes before the result is published.
- **Frames.** A streamed `IterationRecord` carries the step's parameter values by identity path, read from crysta's
  record. Between iterations, and only after the owner has shown the previous frame (`frame_shown`), the job writes
  those values onto a second copy, completes its symmetry, calculates it and delivers each experiment's pattern as a
  frame. A slow owner sees fewer frames; the fit's own copy is touched by the fit alone, so its numbers do not move.
- **Cancel** sets the job's token, which the fit reads through crysta's `should_cancel` between iterations. A cancelled
  fit ends with its partial result, as crysta returns it.
- **A fit waits for a background on its way.** A calculation that can estimate a background, such as the one linked
  data asks for once it has arrived, is published before the fit takes its snapshot: its new rows would otherwise
  count as a write during the fit.
- **The end writes once.** On the owner thread, a fit that returned a result other than `ERROR` is taken only if
  nothing it depends on was written since the snapshot: the calculation stamps (`unchanged_since`, the comparison
  `publish` makes) and the fit's own inputs, which those stamps do not carry — every parameter's value, uncertainty,
  free flag and fit start write identities (an equal-value write included), the fitting mode, the minimizer settings
  and the banks' joint weights. Then
  `adopt_fit_sequence` writes every parameter's value, uncertainty and fit start from the fitted copy, with the rows,
  domain and record of a background the fit estimated, and `publish` writes the pattern the fit's own last calculation left, staged under the stamps the live project now has
  (`stage_computed`). The live project is then in the state a direct fit would have left. Otherwise nothing is
  written: a refusal or a failed fit reports `ERROR` with its reason, a write during the fit `SUPERSEDED`.
- **The result is recorded** (the owner, 2026-10-02): `Project::fit` and `Project::fit_joint` record the fit's
  result on the project (`FitResultRecord`, diffraction-lib's `_fit_result` names plus the producing `descent`, so
  a reopened result names its own minimizer, with each bank's share of a joint fit on its experiment), the CLI's
  fit and the app's alike. Its `profile_function` and
  `background_function` name the peak profile and the background model (`_background.type`) the banks declared,
  each left out when the banks differ; a scan clears it, an undo clears it and Redo puts the fit's back
  ([ADR-0149](0149-undo-and-redo.md) point 8), and the job copies it onto the live
  project with the parameters (`copy_fit_result`). A save hands it to crysta's writer, which writes `_fit_result`
  and `_fit_result_bank` in `analysis.edi` only while one is held; a load reads it back, so a reopened project
  shows its last fit. A file without it loads as before, and a project without one saves its old bytes, so
  `analysis.edi` takes no schema step.
- **Undo** is an `Edit` (`Edit::undo_fit`): `restore_fit_start`, which is `undo_fit` without its calculation, runs on
  a copy, and the restored parameters are written onto the project; the door's calculation follows on the worker.
  A background the fit estimated anew has other rows: the one before it goes back whole, unless it was edited since, and
  Undo starts no estimate.

The app does not edit the project while a fit runs: the door refuses an edit then.

### 10. The engine's thread count

The Performance preference "Cores for fitting" (ADR-0017 §12; "Threads per calculation" until 2026-11-27, Develop's
"Engine threads" until 2026-11-04) sets how many threads crysta uses for every fit and calculation in the process;
before each fit `edi::apply_cores_for_mode` spends them by the fit's mode, so an Independent scan fits that many files
at once, each on one thread, and a Parametric fit that many patterns.

- **Auto** (0, the default) keeps the engine's own thread policy, which honours `OMP_NUM_THREADS` when it is set.
  **A count N** replaces that policy and the environment: the user chose it, so the environment does not override it.
- **Saved per machine**, under `develop/engineThreads` in the app's settings file, never in a project.
  `Globals/Preferences.qml` applies it once the window is complete and again on every change.
- **Process-wide.** `edi::set_engine_threads` hands the count to crysta, and each parallel fill reads it when it
  starts, on whichever thread runs it (the worker, a fit job). Nothing is set per thread, because OpenMP's own setting
  would reach only the thread that made it.
- **The whole team takes part.** With a count N, a fill split into at least N chunks runs on N threads. On the
  desktop the count is the OpenMP region's team. In the multithread web build crysta's own pool starts threads when
  first asked for them and keeps them; a fill waits a tenth of a second at most for the N − 1 threads it admits to
  join, and each then takes its own share of the chunks, so the calling thread cannot finish the work before the
  others start. A browser that cannot start a worker in time gets a fill on the threads that did start, never a stalled
  one.
- **No result depends on it**: a fit or a calculation gives the same numbers for every choice, a Sequential scan too.
  The Parallel fits saved in a scan's project decide where each file starts, so they are never cut to the cores
  (amended 2026-12-24; from 2026-11-30 a count above the cores ran at the cores, which changed the last digits). With
  fewer cores than parallel fits, the files of a batch run in parts, at most one file for each core at once, all from
  the batch's start. This can take longer than batches as wide as the cores, and gives the same results file
  for any number of them.
- The single-thread web build has one thread and shows the preference disabled. The diagnostics show the preference
  and the engine's resulting worker count.

### 11. The end of the program while other work runs

Two kinds of work can outlive the window and use tables that a program's exit destroys. The search for magnetic groups
is one crysta call without a stop signal. A linked scan's download runs on threads that the window never joins, because
a fetch may wait for the window's own thread; once a file has arrived, its copy into the shared cache runs to its end.

The app and its test runner therefore both end with `end_program()` (`app/src/program_end.hpp`), called when the project,
the settings, the log and the child processes are closed. Closing the project, or destroying it, closes its scan first:
no further file starts, and a fetch stops waiting for the window. `end_program()` then drops searches that wait and gives
the work that runs two seconds. If any still runs then, the program ends without destroying the tables; otherwise it ends
as usual. Every search starts through `run_search()` and each download thread holds a `work_token()`, so none is missed.
A part folder that such an end leaves in the cache goes with the next sweep.

### 12. Waits end before their thread is joined

A worker may wait for something only the window's thread can bring: a file of a linked scan, or a block of a linked
series. The window's thread joins workers when a project closes and when the program ends, so every such wait ends first.
The one that runs a job gives it a scope, `edi::ScanWaitCancel`, which says when the job is no longer wanted: the job's
own token on the calculation worker, the closed project for a preparation, the stopped listing for a chart, the ended wait
for a Save. Every wait asks the scopes of its thread; one inside another ends when either says so. `stop_worker_reads()`
ends all of them once the event loop has ended.

So a read belongs to the project whose job runs it, not to the scan it waits in. Two open projects may read one folder:
when the project whose scan answered closes, the other's read goes on through a scan that is still open.

A worker posts to the window's thread under the fetcher's lock, which `RangeFetcher::close()` takes to refuse later posts.
The lock is held for nothing else. An answer that comes after the close starts no more work, and the slot of a scan file is
freed once, by the answer or when nobody can bring one any more.

A Save that downloads linked data goes on only when its own download ended the wait. Otherwise the program is closing:
nothing is written, and the log says so.

## Consequences

- The window stays responsive while a calculation runs; the chart, the tables and the saved text change together,
  when a publication arrives.
- Closing a project waits for the calculation in flight.
- A fit and a preview share the one worker thread. While a fit runs the app refuses edits, so no preview waits
  behind it (§9).
- Each frame of a running fit costs one calculation on the worker, at most one per frame shown.
- The web build runs the same worker on a thread of its own (ADR-0023 §3).

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Hold slider values outside the model while a calculation runs, and publish each result | Rejected in plan review: an older result would publish after a newer value was requested |
| Build the presentation on the worker | Rejected: decimating one curve of 50 000 points takes about 0.2 ms, so the GUI thread builds it and a zoom needs no hand-over |
| One mutex around every crysta call | Rejected: it would stall the GUI thread for the whole background calculation |
| A Qt worker (`QThread`) in the app | Rejected: product logic lives in the core (ADR-0009), and the core tier is what CI runs |
| The door takes any callable, and a copy of the project taken before it is restored when it throws | Withdrawn after three code reviews each found a route the restore missed (§8): the guard is over everything a change might do to the object graph, so the class stays open |
| Stage a change on a copy and commit it back into the live objects by value | Rejected: the commit back is that same restore, now on every edit, and every change would have to address a project it is given instead of the objects it holds |
| The door takes any callable, and every caller must validate before it writes | Rejected: a rule the type does not hold is kept until the first caller that breaks it |

## Selected native source for the ThreadSanitizer witness

The FIRST `tools/ci/tsan-worker.sh` instruments the same native source selected by
`build-crysta.sh`, always from an export: `build/crysta-src` on the ordinary route, and on an explicit
`CRYSTA_SDK_DIR` the manifest's commit exported out of the repository `CRYSTA_CONSUMER_SRC`, whose checkout
and untracked files are not read. `tools/ci/crysta_source_tree.py` computes the Git tree id of the exported
files themselves and compares it with the SDK manifest's `source_tree`. A missing, changed or added file, or
the source of another commit, refuses before configuring. A configure failure prints where it failed and a
compile error its file, line and message, so the log does not quote crysta's source. The check comes before
replacing the sanitizer tree. The SDK remains read-only. The original instrumented
build, negative control, probe, report checks and native cache, keyed by the tree, remain the
witness; a successful uninstrumented consumer build cannot substitute for it.
This source selection change requires independent execution on both routes; it
does not establish that either witness or the full candidate suite passed.
