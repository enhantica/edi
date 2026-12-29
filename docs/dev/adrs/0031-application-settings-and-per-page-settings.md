# ADR-0031 — Application settings and per-page settings

- **Status:** Accepted
- **Date:** 2026-10-11
- **Implementation:** 🟡 Partially implemented — the desktop store and its one-time carry-over, the Settings tab on
  every page ("Pattern updates during a scan" on the Analysis page), the shown path with
  Open folder and Reset, the window's geometry, the recent and last projects and each project's selection; the
  browser keeps local storage until its measurement (4)
- **Priority:** Medium
- **Forward constraint (binding on new features):** a setting about how the app looks or behaves on this machine goes
  in the app-settings store, never in a project's `.edi` files; a setting that changes what a project calculates or
  fits goes in the project.

## Context

edi keeps two kinds of state. A project's data (its structures, experiments and analysis, with their options under
each page's Main and Extras tabs) is written to the project's `.edi` files and travels with the project. Other state
belongs to the person and the machine: the preferences in the app bar's dialog (ADR-0017 §12), the window's size and
place, the projects opened lately, the y-axis scale chosen on a chart, how often a followed scan redraws its pattern
(ADR-0029).

Today the second kind sits in one file the base's `Settings` objects write (`settings.ini` in the platform's
application configuration folder; in the browser its text is kept in local storage, ADR-0023 §5). Nothing says which
side of the line a new setting falls on. A choice that belongs to one page, such as the pattern updates, has no home of
its own: it sits among the Analysis page's Extras, next to project options it has nothing to do with. The settings
file's place differs per platform and is not shown anywhere, so a user who wants to see it, copy it or start afresh has
to know where Qt puts it.

## Decision

1. **The split.** A project's data, Main and Extras on every page, lives in the project's `.edi` files. Four view
   settings belong to the project and are in `.edi`: structure view, correlation level, chart x axis and Evolution
   chart. Everything else lives in one app-settings store and never in `.edi`:
   - the app bar's settings (the Preferences dialog);
   - each page's Settings tab (2);
   - the window's size and position;
   - the last open project and the recent projects;
   - for each project, the structure and the experiment last selected in it, keyed by the project's path;
   - for each project, its scan views' Stacked spacing and Map direction (edi ADR-0041), keyed the same way, so a
     project reopens with them (the owner, 2026-10-26).

   A project opened on another machine, or by someone else, opens with that machine's settings, and changing a
   setting never marks a project modified. The report's settings are project data, not app settings (ADR-0036 §7):
   the Analysis page's correlation level and its chart's x axis are `analysis/analysis.edi` items, the Report page's
   Contents and Embed choices `reports/report.edi` items; only the Embed default for new projects is a preference.
2. **A Settings tab on each page.** Each workflow page's sidebar gains a Settings tab beside Main, Extras and Text. It
   holds that page's options that only change what the app shows or how it behaves, in groups, as Main and Extras hold
   project data. They are kept in the app-settings store under the page's name and apply to that page, unlike the app
   bar's settings, which apply to the whole app. The Analysis page's Settings tab is the first: "Pattern updates during
   a scan" moves there from Analysis, Extras. A page with no such options has its Settings tab disabled, as an empty
   Extras tab is (the owner, 2026-10-14).

   A choice made on a chart lives on the chart only, never also in Settings (the owner, 2026-10-21): each choice has
   one place. The pattern chart's y-axis type (linear, square root or log) and the Experiment chart's x axis are on the
   chart's own selectors. The chart still keeps them in the app-settings store under the page's name (7), so the chosen
   scale is kept.

   Extras holds what the `.edi` project saves; Settings holds how the app runs and shows it (the owner, 2026-11-04).
   So each page's Settings tab also has a read-only Performance group naming the Preferences count that applies there,
   with a link that opens Preferences on its Performance tab (ADR-0017 §12): "Cores for fitting: …" on the Analysis
   and Experiment pages. For a powder the Experiment page's Settings tab also has Reflection columns, above Performance:
   whether the reflection table adds each reflection's sizes and strain (the owner's GUI rule of 2026-12-05, a view option on
   Settings, laid out as the Analysis page's Parameters shown).
3. **One ini file on the desktop.** The store is `QSettings` in `IniFormat` on every desktop platform, one file named
   after the organisation and the application: `~/.config/EasyDiffraction/EasyDiffraction.ini` on Linux and macOS,
   `%APPDATA%\EasyDiffraction\EasyDiffraction.ini` on Windows (the organisation was `EasyScience` before ADR-0091). Not the native formats (a property list on macOS, the
   registry on Windows): the file is the same text on every platform, a user can read, copy or remove it, and a bug
   report can include it.
4. **The browser.** The web app keeps the `.ini` file only where the page's files persist across reloads (WasmFS on the
   browser's private file system or on IndexedDB). Otherwise the settings stay in the browser's own storage, as now.
   Which of the two the web app uses is decided by measurement: in each browser edi supports, the time to read the
   settings at start and to save a change, and whether a reload keeps them.
5. **The file is shown.** The app bar's settings show the settings file's full path, with "Open folder", which opens
   the folder in the system's file manager, and "Reset to defaults", which returns every setting to its default after
   a confirmation. In the web app the path reads "stored in this browser" and there is no "Open folder".
6. A demo capture or a test run keeps its own fresh settings folder (as now), so it never reads or writes the user's
   settings.
7. **The groups.** The store's groups are named for what holds them: `Appearance` (`colourScheme`, the one figure palette since
   2026-10-26, edi ADR-0038; a stored `patternColourScheme` of 2026-10-22 is read into it once and cleared; the Stacked
   and Map colours are chosen beside it in the dialog and kept in `ScanViews`), `Projects`
   (the defaults for new projects, `recent` and `last`), `Window` (`x`, `y`, `width`, `height` in logical pixels; a
   position on no screen, including a gap between displays, is moved onto the primary screen), one group per page
   (`Analysis`: `scanPatternUpdates`; `Experiment`: `reflectionSizes`),
   `PatternChart` for the one pattern chart every page shows (`yScale`, `structureCurves`, `legendShown`,
   `hoverShown`, `pointerMode`, `measuredStyle`; amended 2026-10-21: the Analysis and Experiment charts' y scales and the Experiment
   chart's x axis merged into it, the x axis being the project's own for every page, edi ADR-0017 §15), `ScanViews`
   for the Stacked and Map views (`stackedPalette`, `mapColours`, `mapSmooth`, `stackedReversed`; edi ADR-0041; the included range only is `Charts/includedOnly`, every pattern chart's), `Selections` (each project's structure, experiment and
   scan dataset file, keyed by the project's folder) and `ProjectViews` (each project's `stackedSpacing` and
   `mapDirection`, keyed by its folder; written when changed and at every save, so a project saved to a new folder
   takes them along). Today's `settings.ini` is carried over once: a key the store
   holds is never overwritten, the keys that moved go to their groups, and a marker keeps a later start from carrying
   anything again.

## Consequences

- Projects carry no machine state: two users' copies of a project stay identical whatever each of them chose to see.
- A new option that only changes the view goes in a page's Settings tab and the store, never into the `.edi` schema.
- Settings saved before this change are in today's file. The release that builds this decision carries over, once, the
  keys it keeps, so nobody loses their preferences.
- On macOS and Windows the settings are not where many applications keep theirs (a property list, the registry).
  Shown in the app bar's settings with "Open folder", the file is easy to find.
- The browser's choice of store waits for its measurement; until then the web app keeps its settings in local
  storage.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Native `QSettings` formats (a property list on macOS, the registry on Windows) | Rejected: a different store per platform, not one text file a user can read, copy, remove or attach to a report. |
| A user selector between the ini file and the native store | Not taken: the choice would itself have to be read from a fixed file before the settings are, switching would need the settings moved from one store to the other, and the web app has no choice to offer. |
| Page settings among each page's Extras | Rejected: Extras holds project data written to `.edi`, so options there look like part of the project. |
| A chart's display choices also in the page's Settings tab | Rejected by the owner: one choice in two places, and the chart already shows it. |
| View settings in the project's `.edi` files | Rejected: they would travel with a project to another machine and person, and a change of view would mark the project modified. |


## Native owner for the original Main window-geometry procedures

The FIRST app-settings owner is this ADR's `Window` group. Prior art is Main.qml's storeGeometry /
restoreGeometry, geometryRestored startup gate and x/y/width/height notifications, together with
ApplicationInfo::onScreenPosition. The pinned EasyApplication ApplicationWindow also has its
existing ApplicationWindow.Geometry alias settings; Main restores its Window group after the base.
That base and both existing lifecycles remain unchanged. No second settings store, writer, cache,
QObject, controller, timer or persisted field is introduced by this extraction.

ApplicationInfo executes the original store/restore procedures against the actual Main window and
existing Settings object. Main's original public method names remain one-line native dispatch;
startup and geometry notifications still use those hooks, and restore still invokes the actual
window.storeGeometry hook after geometryRestored publication. WebFiles::available is the existing
constant native platform getter and is consumed only at its original short-circuit points. No eager
WebFiles argument, new minimized/hidden/owner/retirement guard or geometry snapshot is introduced.

Preserve original read and setter order, repeated visibility and settings reads, Qt conversion,
reentrant notifications, maximized/fullscreen exclusion, invalid-kept-size/default branches, browser
coldness and existing onScreenPosition result/primary-screen/no-screen behavior. Settings still
belong to the machine and do not modify project data. The screen-placement method is unchanged;
restore uses the same actual meta-call before reading its point fields. This finite pair removes
its procedural JavaScript decisions while retaining declarations, method dispatch and existing
startup scheduling. Other Main/focus/project/geometry procedures remain separate migration work.

Independent unchanged-original and identical-post controls must cover startup/default/kept size,
all geometry and visibility branches, web availability, current setter/reentry order and the normal
settings writer/readback, using actual window/Settings/Qt identities. This source-only extraction is
not a build, runtime, platform, full migration or task-acceptance claim. The unrelated external
ai-assistant-on-dev workstream is not copied or changed and still requires eventual reconciliation.


### One kept size, applied before the window shows

The base components also keep the window's size, the maximized one included, and showed the window with it before the
`Window` group replaced it. On macOS the window was then maximized again while its content was laid out for the kept
size. The `Window` group is the one that counts, since it holds the size to go back to:

- The window is shown only after that size is applied. The base's group is still written, and gives the size only when the
  `Window` group holds none.
- `state` is kept beside the size: `windowed`, `maximized` or `fullscreen`. A closing or minimized window stores nothing.
- The geometry is stored once it stands still, because macOS changes the size before the state when it maximizes. With a
  maximized or full screen window, the last rectangle that stood before that change is stored, however short ago the
  window was moved.
- A window larger than the screen's free area is made as large as that area.
- If the system changes the size as the window is shown, the content is laid out for it before the first picture.

## Native preference and shared view procedures

ApplicationInfo executes Preferences' reset, application, legacy-palette reconciliation and immediate settings writes, extending its existing settings/thread owner. The original property order, stored keys and synchronization calls remain; no second preference store or new default is introduced. The preferences dialog's recursive row discovery, reduce callbacks and natural sizing run on the same VM with original method/receiver/coercion behavior. Shared field-title and workflow layout loops, anchor changes, tab selection and completion sequencing execute in the same existing native UI owner. QML keeps visual declarations and bindings.

Qt.binding requires its actual compiled QML expression function. Existing entries therefore retain only inline binding-installation callbacks, invoked by native procedures at the original points. These callbacks contain no admission, validation, selection or layout decision logic. No JavaScript source is evaluated and no replacement QML helper contains the moved procedures. Desktop and WebAssembly compilation and complete input/layout/persistence/runtime checks remain required after migration.


## Native recent-project persistence and navigation

ApplicationInfo executes RecentProjects' browser/recovery-row construction, path/key/open decisions, recent filtering/deduplication and Settings writes, in-place row updates/removal and startup selection. The first store remains RecentProjects' Projects Settings group described above; Session, WebStorage and the existing ListModel remain the opening/storage/row authorities. Paths, order, duplicates/admission, synchronous settings-triggered refreshes and browser recovery/drop behavior retain their original sequence. No recent-project store, controller, cache or alternate persistence policy is added. Script methods, callbacks, coercions, literal fields and translations remain current-VM operations.


## Selection persistence after presentation

A changed structure/experiment selection updates the UI immediately and restarts a single 200 ms persistence
timer. It stores only the latest selection after a short burst of navigation. Unchanged publications schedule
no selection write. Project destruction flushes an outstanding selection before its view-models are released;
initial selection restoration still records the initial value once. This keeps QSettings' atomic-file flush and
lock out of the direct pattern-switch callback, where the NCAF debugger replay caught synchronous fdatasync.
It changes no scientific state or project files. A crash during the short debounce interval can retain the
previous UI selection, but normal close records the final one.
