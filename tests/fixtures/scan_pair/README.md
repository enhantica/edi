# A scan's time against the last published release

The night's `performance · Linux` job fits the same 162-file scan in two finished
apps on one machine: the last published release and the app this run built. It
builds neither.

- `interface.json` names the release, the digests of its archives and the timed
  scenario. It is the only place that names the release: with each new release,
  put its version and the digests GitHub shows for its five
  `component-linux-x86_64-org.easydiffraction.app-*.7z` files there.
- `release.py` fetches those archives and refuses one with another digest.
- `measure.py` runs one warm-up per app and then pairs, each pair starting with the
  other app, until three in a row are quiet: neither app's own times differ by more
  than 3 %. It begins at most twenty pairs, and none later than 12 minutes after the
  first. Every run gets a fresh copy of the same project. It records the app's own
  time, the exit status, the commits and digests, and gives no verdict.
- `oracle.py` checks that the record is complete and belongs to this run, and
  compares the medians of the first three quiet pairs in a row with the limit of 1.05.
  A pair measured after them is refused, so nobody can choose. If no three pairs in a
  row were quiet, the comparison is inconclusive and fails.

The scenario is `perf-fit-adaptive-pattern`: Start to the end of the fit, with the
chart shown and the default settings. The app checks that all 162 files were
fitted before it records the time. Both apps must have the same timing code
(`timing_code` in `measure.py`), or their times would mean different things.

Reset is not timed. The older scenario `perf-162f` asks for it, and release 26.21
refuses: "The current project change is still being published".

`check_cli_run.py` and `strip_fit_state.py` serve the command line's timing too.

## The resume test's observer (`protocol.py`)

The short resume test uses the normal-app test observer switch
`EDI_TEST_OBSERVERS=1`, which requires actual pytest context and refuses ordinary
launches: `edi_app --test-observer scan-cycle <project> resume`.
Publish `ready` after opening settles. Each JSON event carries the supplied
project, actual compiled app/SDK identities and fit running/scanning/counters.

The producer sends `{"command":"start","nonce":"..."}`. Report the same
nonce on subsequent documents. `inner_fit_started` identifies the actual inner
numerical fit and has `file` plus the free-parameter `start_values` map; a generic
processed-file callback or a replayed CSV row cannot replace that observation.
`file_fitted` reports actual fitted files. A `terminal` document is emitted on
the next event-loop turn after the scan is finished and its completion work
settles, with running/scanning false and the final counters. It also includes
the displayed terminal result's `success`, `iterations`, `reduced_chi_square`
and the actual model's `parameter_values` map. A completed resume acknowledges
Start without starting a worker and emits `terminal` with no inner-fit events.
For a completed scan, use the ordinary dataset selector to show the last
processed row before publishing ready; its persisted per-file result and model
values are then the displayed terminal projection. Do not make unavailable
Start launch a worker merely to produce an observation.

For `resume`, connect every public FitViewModel signal before Start. Name the
connections in ready.signals_watched and emit fit_signal with its signal name
for every actual emission, including after terminal. Report the complete
inner-fit/file-fitted event stream and then
wait live for 1200 ms after terminal before `quiet_complete`; the state and fit
signals must remain unchanged in that window. This is outside performance
measurement. The observer must keep its actual signal connections alive.
