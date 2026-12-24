# 0007. CLI surface (C++, Python-free)

- **Status:** Accepted
- **Date:** 2026-07-04 (D6 ratified by the owner the same day)
- **Implementation:** 🟡 Partially implemented — E01 built the `easydiffraction` CLI stub (a thin `main()` over the core, Qt-free); v1 load/calculate/fit/round-trip is E03.
- **Priority:** Medium

**Amended 2026-07-04 (D8 — shipping embodiment):** the CLI is a **tiny Qt-free console binary**
built from the same tree and shipped **in the same QtIFW installer as the app** (a selectable
"Command-line tools" component) — no separate CLI product or installer. See Decision pts 5–6 for
why a single dual-mode GUI binary was rejected.

## Context

edi ships a command-line surface as one of its four delivery targets (ADR-0001/0002). crysta's
roadmap decision 20 already specifies it: **"CLI `easydiffraction` (C++, Python-free)"**, bound at
crysta **C10**. The earlier draft of this ADR floated a Python CLI on `edi/lib` as the fast v1 path —
that made sense only under a Python-native `edi/lib`; with the product core in C++ (ADR-0009) the
Python CLI loses its one advantage and adds a runtime for nothing. The owner ratified the C++ CLI
(D6, 2026-07-04).

crysta's own `crysta fit <project-dir>` (its ADR-0040) remains the *engine's* CLI; the product CLI
here drives the user-facing API and is what end users script.

## Decision

1. **The product CLI is C++ and Python-free**, lives in `edi/cli`, and is a **thin `main()` over the
   C++ product core** (ADR-0009) — no product logic of its own, no Python runtime. Distributed as
   the **`easydiffraction`** binary (crysta decision 20 naming).
2. **It drives the same user-facing API** as the other surfaces (ADR-0001): no CLI-only
   reimplementation of project/model logic.
3. **v1 scope:** load an `.edi`/project, run a calculation and a refinement via crysta (progress to
   stdout, results to stdout/JSON), and round-trip the project — the same operations the app drives,
   scriptable and CI-friendly.
4. A `python -m edi …` convenience entry over the `lib` bindings **may** exist later for pip users;
   it is a shim, not the product CLI, and is explicitly out of v1 scope.
5. **Shipping: one installer, two thin entry points (D8).** The **QtIFW installer** ships the GUI
   host and the `easydiffraction` console binary together (the CLI as a selectable component, put on
   PATH where the platform allows); there is no separate CLI product to version/sign/distribute. An
   optional **lean CLI-only archive** (core + CLI, no Qt) for clusters/CI may be produced later from
   the same tree.
6. **The CLI binary is Qt-free** — it links the product core (+ crysta) and a minimal argument
   parser only. This, rather than a dual-mode GUI binary, because of two platform traps:
   (a) **Windows console semantics** — a GUI-subsystem executable invoked from cmd/PowerShell does
   not attach to the console and the shell does not wait for it (no stdout, broken `&&`/exit-code
   contract); the standard fix is exactly a console-subsystem companion binary. (b) **GPU-less
   Linux nodes** — a GUI-linked binary carries Qt Gui/Quick/GL **load-time** deps that can fail
   before `main()` runs on headless clusters; the Qt-free CLI has none. Complementary, not a
   substitute: the GUI host also supports `-platform offscreen` for headless **rendering** (future
   batch report/chart export) — that path is for rendering tasks, the console binary for compute.

## Consequences

- A single, small, directly-executable binary — no interpreter to install; ideal for CI, clusters,
  and scripted pipelines. Its behaviour cannot drift from the app/lib because all three consume the
  same core (ADR-0009).
- The CLI depends on the core (E02) and crysta's C++ API; it is scheduled after the core exists
  (E03, gated on E02) and aligns with crysta C10.
- Headless testing of the product layer becomes cheap: the CLI is the natural harness for
  round-trip/parity fixtures.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Single dual-mode binary (GUI + `--no-gui` in one executable) | Viable on Linux/macOS (choose `QCoreApplication` vs `QGuiApplication` from argv), but on Windows a GUI-subsystem exe breaks console scripting (cmd doesn't wait, no stdout/exit codes — needs a console shim, i.e. a second binary anyway), and Qt Gui/GL link-time deps can fail to load on GPU-less cluster nodes. Rejected (D8) for two thin binaries in one installer. |
| Fully separate CLI deliverable (own installer/archive) | Two artifacts to version/sign/distribute for no user gain; the lean CLI-only archive remains an optional later add from the same tree. Rejected (D8). |
| Python CLI on `edi/lib` (the earlier draft recommendation) | Only advantageous if the product layer were Python; under ADR-0009 it adds a runtime + a second wiring for nothing. Rejected (D6). |
| Reuse crysta's `crysta fit` as the product CLI | That is the engine's CLI over `.edi` dirs, not the product API surface. Complementary, not a replacement. |
| Both CLIs as co-equal products | Two behaviours to keep in parity for no user gain; the optional `python -m edi` shim covers pip users later. Rejected for v1. |
| No CLI (app + lib only) | The owner explicitly wants a CLI surface. Rejected. |

## Standalone release archives

The standalone executable exposes `edi fit` through the same core fitting
and report functions as the Python entry point. Its version is the prepared
release version. The Windows, macOS and Linux ZIPs each contain the executable
and its license notices, with separate online installer assets for the GUI.

Release builds link the same accelerated native SDK as the desktop and Python wheel. The
archive carries the required SDK runtime libraries beside the executable, with relative loader
paths. Linux keeps the C++ runtime static and the system C library as the platform boundary;
Windows uses the SDK's release DLL runtime. The wheel also keeps its existing private static
C++ runtime on Linux to protect processes that have already loaded a different C++ runtime.
Qualification runs the extracted executable and checks its dependencies,
version and fit against a saved project. The public download page exposes
only CLI ZIPs present in published GitHub releases.


## Process performance selections

The standalone fit command and Python fit entry expose the existing app Performance selections as --threads auto|N
and --parallel-fits N, and as --cores auto|N, the app's one Cores for fitting, which the fit spends by its mode and
which replaces the other two when given. Python calc also accepts --threads. Both hosts forward to the existing
edi/threading.hpp setters before loading/fitting/calculating; Python uses private binding forwards used by its real
CLI, with no additional public Python settings surface. The first implementation is the app Preferences
calculation/scan fields and the existing shared engine policy. No scheduling, thread pool or project-state
implementation is duplicated.

Defaults are Auto and one scan fit at a time on every invocation. Explicit counts are positive decimal
integers representable by the engine's count type; malformed, zero, missing and overflowing input is a
usage error before a fit. Both space and equals forms are supported. Settings apply to this process and
are not saved as project preferences or minimizer conditions. Existing output channels are unchanged.

The engine owns the interaction: parallel scan files each run on one thread. Sequential files grouped
for parallel fitting start from the preceding group's result, so choosing more than one parallel fit can
change the starting values and fitted results. The default one-at-a-time choice retains the strict
predecessor chain. The CLI help and fit guide state this same behavior as the app/core contract.

--threads and --cores never change a result: a sequential scan keeps the Parallel fits saved in its project, and with
fewer cores the engine fits each group in several parts from the same start. A --parallel-fits count larger than the
saved one is used in its place for that run and can change the results; a smaller one, and the default, leave the
saved one.

The native artifact source inventory includes the existing compiled acceptance-fixture tree and native
integration sources as well as unit/probe sources. This covers the first single-crystal observer and the
new CLI performance observer together, including future fixture directories, so an uncommitted observer
input cannot be treated as the committed native build. The native artifact transport now binds the
current SDK manifest/library and Python ABI before reuse (ADR-0083).


## Bounded scan progress rows

Both CLI hosts use one private core table projection: a heading line (`Sequential fit:` or
`Independent fit:` and the project), a blank line, the column names, then one row per completed
file. The columns come in groups separated by ` │ `: Progress │ OK, Failed │ Elapsed, Left │ Chi2,
Chi2 range │ File, with two spaces between the columns of a group. Number headings are
right-aligned over right-aligned values, and Progress and File left-aligned over left-aligned
values. Progress is a bar of ten block characters, two spaces, the percentage right-aligned in six
characters, two spaces and the count of completed files, e.g. `██████░░░░  57.0%  24972/43802`.
Elapsed is headed `Elapsed` always and counts this run only, and Left uses only the completions
covered by that clock. Chi2 is the last completed fit's and Chi2 range the lowest and highest so
far, e.g. `0.07-1.60`, in the fit tables' number format (a decimal with two places for
0.001 ≤ |x| < 1000, else three significant digits in e-notation). File names the last finished file
without its extension. Unknown totals have no percentage or Left. Every row keeps every separator,
empty cells included. The final row is the scan's summary: it keeps the last file, Chi2 and the
final range, leaves Left empty, and no summary line follows it; a run that fits no new file prints
that row once, its Chi2, Chi2 range and File from the last completed row. The original public
scan_progress_line remains available for callers and shares the duration/ETA calculation.

On a terminal, each update sizes every column to its current value, never narrower than its
heading. When a width changes, the heading line and the row are redrawn together (cursor up one
line, clear, reprint both); otherwise only the row is rewritten. A column shrinks only after its
values have stayed narrower for two seconds, so alternating lengths do not flicker, and updates are
limited to about ten a second, the final row always drawn. The terminal width is read on each
event, leaving its last column unused to prevent automatic wrapping. File takes what the other
columns leave: a long name is shortened in the middle with `…`, down to twelve characters, then
File is dropped, then Chi2 range, Chi2 and Left in that order; Progress, OK, Failed and Elapsed
always stay and the row never wraps. Widths are counted in characters, not bytes, because the
bar's blocks and the ellipsis are one column but several UTF-8 bytes.

Output that is not a terminal keeps one complete line per completion at realistic fixed widths,
each at least its heading: the count, OK and Failed from the total file count, Elapsed and Left
`59m59s`, or `9h59m59s` when the first estimate of the whole run is over an hour, Chi2 `99.99` and
Chi2 range `99.99-99.99`; a wider value widens its column once. The private functions are host
plumbing, outside the public Python surface. Machine records and saved scientific values are
unaffected.

Manual Undo output takes its version header from the linked engine's existing error-record
emitter, through the same private header validator used by the descent-listing comparison.
The helper refuses malformed, missing, unterminated or duplicate headers. Crysta's own manual
Undo emitter uses kFitReportSchema directly. There is no separately maintained version literal;
restored-parameter fields, dry mode, quiet mode and persistence rules remain unchanged.
