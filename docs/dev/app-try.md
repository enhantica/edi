# Capture a desktop app state

Build the app once with `pixi run -e app app-build`. Then run:

```text
tools/app/try.sh <example-id | project-folder> [--page analysis|experiment|structure|project|report] [--tab <sidebar-tab>] [--cold-cache] [--steps "<demo action> ..."] [--wait-files N] [--fit] [--out DIR]
```

```bash
tools/app/try.sh pd-neut-cwl_cosio-d20_scan-linked --page analysis --cold-cache
tools/app/try.sh pd-neut-tof_ho2bacuo5-wish --page experiment --tab basic
tools/app/try.sh "/path/to/my project" --page analysis --steps 'mainArea.tab.pattern statusBar.warnings'
```

The app opens the project directly and defaults to the Project page. A project folder
opens as a temporary copy, so a fit changes nothing in it. The command prints
the PNG paths, status-bar messages, warnings, errors and the full log's path.
It leaves the generated `workflow.js` with the captures in a new temporary directory,
or in the empty directory passed to `--out`. Reuse the script with
`edi_app --demo <empty-directory> --demo-script <workflow.js>`. Scripted demo
captures use the same action names as [documentation captures](adrs/0060-scripted-gui-documentation-captures.md).

Pass actions in order. Quote an action containing spaces inside the step list,
for example `--steps 'parameters.nameFilter "type:unit cell"'`. An unavailable
control stops the run and lists the controls available on the current screen.
Use `--fit` to fit after the supplied steps. It fails if one of them left a fit
running: end them with `wait-fit choose:OK`, which also closes the results.
`--wait-files N` captures the scan after N fitted datasets or when the fit ends. Use
it with `--fit` or after a step that starts a fit. The step `wait-iteration:N`
captures a running fit at iteration N and fails if the fit ends before it. All of
these wait for linked data to download first, and the command fails with the reason
if the fit does not start.

`--cold-cache` gives the app a fresh download cache for this run. Linux uses the
same headless OpenGL setup as documentation capture. To choose another build, set
`EDI_DOCS_APP` to its executable. To use Qt's software renderer, set
`QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software`.
