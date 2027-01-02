# 0060. Scripted GUI documentation captures

- **Status:** Accepted
- **Date:** 2026-10-30
- **Implementation:** 🟡 Partially implemented — the native capture runs by hand (`tools/docs/capture-gui.sh`); a CI
  capture job is later work; the fast replay runs on CI
- **Priority:** Medium

## Context

The user documentation needs an illustrated walkthrough that can be redone whenever the app changes: Home, a new
project created through its form, a structure and an experiment imported separately, a fit, then Report, with one
screenshot per enabled sidebar tab. The state on each image has to come from that workflow, not from opening a finished
project. The documentation site also needs to know where each control sits on the image, so it can draw highlights.

The app already has a capture path: the demo driver (ADR-0015, ADR-0017) clicks named controls in the real app, uses
isolated settings and saves a settled frame per step. Documentation extends it rather than adding a second one.

## Decision

`edi_app --docs-capture OUTPUT` runs the bundled `app/docs/y2o3-spodi.js` plan; `--docs-script FILE` runs another plan
with the same schema. Both are exclusive with `--demo`. Documentation uses the demo driver's actions and settle logic.

A plan is a JavaScript expression returning `schema: 2`, one `example` id and a `build(capture)` function. The app
resolves the id in the bundled catalogue, copies that example's separate inputs (never `project.edi`) into the output
folder with their hashes, and passes their paths to `build`. `build` returns named steps: actions, description, page,
sidebar tab, highlight targets and whether to save an image. Step ids are checked as unique safe filenames. The default
`creation` workflow refuses every whole-project load; `workflow: "reference"` may open exactly its declared bundled
example, for scan and joint-fit views. The manifest records which workflow ran.

File imports call the same `loadStructure`, `loadExperiments` and `loadData` methods as the file chooser's accept
handlers; the system file picker is not automated. With `inputs: "cif-and-data"` the structure is exported as a CIF and
the measured columns as XYE from the chosen example, so the walkthrough starts from ordinary input files.

Sidebar tabs are checked after navigating: a disabled one is recorded as skipped, an enabled one is clicked and
captured. Analysis and Report images need a finished fit with its results popup closed, except Analysis steps marked
`fitPhase: "setup"`.

Each image gets a JSON sidecar: logical and pixel size, source commit, GUI base commit, script and image hashes, the
page, sidebar and fit state, and every named visible item's bounds in image coordinates after clipping. Selectors add
their option tokens, labels and the selected token from the native `OptionListModel`; controls with an icon add its
Font Awesome name. Highlight targets must exist exactly once. The layout is read twice around the frame and must not
change. `manifest.json` stays `running` or `failed` until every step completes.

The app bar, status bar and the two file-choice columns get object names. That changes identification only.

The demo driver's visibility check uses an item's layout rectangle and its ancestors' clip rectangles, the same as the
sidecar. A text field's painted-text rectangle can be empty after its text is cleared while the field is still usable.

Reference plans may take up to 30 s to settle a frame, since large projects build their pages for longer. Ordinary
demos and creation plans keep the existing bound.

### Local demo scripts

`--demo OUTPUT --demo-script FILE` uses the same schema and step actions for local
reproduction. Its `build` function takes no fixture inputs, and the script may
open a project directly and capture any fit state. The demo writes PNGs and
reports the available controls when a step fails. Published walkthroughs still
use `--docs-capture` and its fixture and layout checks. See
[Capture a desktop app state](../app-try.md).

### Fast replay and the lesson timing model (amendment, 2026-12-01)

`--docs-replay` beside `--docs-capture` replays a plan as fast as the app can follow it: the same actions with the same
real mouse and key events, the same visibility checks and the same scientific checks, but no image, no sidecar and no
frame comparison. Qt's animation speed modifier makes every animation end at once, and a step settles once the project
has no calculation in flight, no example being fetched and no page being prepared for 100 ms. A press schedule (the
dataset presses that run 100 ms apart) runs without its spacing. Waits on work (a fit, a scan, an online search) wait
as before. The output folder gets `replay.json` in place of `manifest.json`: one receipt per step with each action, its
elapsed time, and for a click, a hover or a group's fold its target's visible rectangle and where the learner's pointer
came from (the last target, the window's centre at first). A replay that cannot finish fails as a capture does, naming
the step. It is a dev CI check on the app's Linux job.

`tools/docs/lesson_timing.py` reads the receipts and estimates how long a learner takes, from published values only,
never from our replays: 238 words a minute for reading English non-fiction (Brysbaert 2019); Fitts's law for a mouse,
-0.107 s plus 0.223 s a bit with the index of difficulty log2(D/W + 1), D the move's length and W the target's width
along it (MacKenzie, Sellen and Buxton 1991); and the keystroke-level model's 0.28 s a key, 0.1 s a button press or
release, 0.40 s a move of the hand between mouse and keyboard and 1.35 s of mental preparation before a click or a run
of keys (Card, Moran and Newell 1980). A wait the learner sits through counts at the replay's measured time. Given
several receipts it estimates their merge, and with `--split-at` the two parts of a split.

## Consequences

- The documentation site imports a finished bundle and checks hashes, sizes, page and sidebar coverage and the
  post-fit state before it builds any page. Instructions for running and importing a capture are in
  [app/docs/README.md](../../../app/docs/README.md).
- A plan selects its example with one `EXAMPLE_ID`. The creation plan supports one structure and one constant-wavelength
  powder experiment with measured data; other cases refuse with a reason.
- Every content picture of the site has a thin border, lighter or darker than the page with its theme, except the five
  drawings of the user guide's Concepts page, which have frames of their own.
- One command, `tools/docs/capture_all.py`, takes every app picture of the site again, except those in
  `assets/gui/assistant`: they show a live conversation and are taken by hand when the look of the app changes.
  `--only SET THEME` takes one set in one theme and keeps the other images. The test takes all ten parts, each as a test
  of its own, so that none reaches the limit of one test.
- Option lists and icon names in the docs come from the app, so the docs cannot list options the app does not offer.
