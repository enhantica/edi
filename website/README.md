# The EasyDiffraction website

The public site at <https://easydiffraction.org/>, built with [Zensical](https://zensical.org). EasyDiffraction is
the public name; `edi` is the package and code name. The site has Home, User guide, Application, Python, Command
Line, Physics and About. Each interface has the same menu as the User guide: Start here, then an Analysis workflow with
Project, Structure, Experiment, Analysis and Report, then Examples at the bottom. In Application, each stage's entries repeat the app's
sidebar groups ([ADR-0015](adrs/0015-application-menu-follows-the-sidebar.md)).

The Pages workflow publishes this site from the stable release tag to <https://easydiffraction.org/>.
It preserves the browser preview at `/webapp/`. See [Building the public site](../docs/dev/public-site.md).

## Build and preview

```sh
pixi run site-build
python -m http.server 8873 --bind 127.0.0.1 --directory website/_build
```

Then open <http://127.0.0.1:8873/>. `site-build` renders the generated pages, builds `surfaces/` with
`zensical build --strict`, writes plain Markdown under `reference/` and a root `llms.txt`, and checks the generated
links, the Physics catalogue headings and the parameter reference. Pages passes
`--base-url https://easydiffraction.org/`.

## Layout

- `surfaces/`: the site itself: `mkdocs.yml`, the pages in `docs/` and the theme overrides in `overrides/`.
- `render_*.py`: generators the build runs. They write the interface pages, the experiment tags, the workflow pages,
  the parameter reference and the learning comparisons from committed snapshots.
- `import_gui_captures.py`, `capture_interfaces.py`, `capture_learning.py`: import the app's documentation captures
  (`tools/docs/capture-gui.sh`, see `app/docs/README.md`) and make the comparison figures.
- `checks/`: the capture validator and browser checks.
- `adrs/`: the site's design decisions. `DESIGN.md`, `CONTENT-SOURCES.md` and the other notes record where the
  content and the design came from.

## Native reference and teaching assets

The project's documentation architecture decision governs the site; the ADRs in `adrs/` record the implementation detail.

Build the native app's optional `edi_doc_metadata` target and save its stdout as dictionary JSON. In the same edi Python
environment, run `tools/docs/python-reference.py --dictionary dictionary.json --output python-paths.json`. Import those files with
`render_parameter_reference.py --import-native . --dictionary dictionary.json --python-paths python-paths.json
--sdk-library SDK_LIBRARY`. This keeps the SDK and source hashes and the Python binding commit. Ordinary builds render
the committed snapshots and check every native documentation target. When only Python names changed, run
`python tools/docs/python-reference.py`, then `python website/render_parameter_reference.py`; `pixi run cli-projects`
checks the stored names against the built module. The tag chips need no snapshot: `render_experiments.py` reads the app's `app/examples/tags.json` and the drawing in `TagChip.qml`.

`capture_learning.py --edi-root .` uses the example the GUI manifest selects, calculates and fits a copy of it, and
exports Plotly SVGs on matching axes and a terminal transcript. It needs an installed Chromium browser; set
`BROWSER_EXECUTABLE` if it is not `chromium`. For the Application tutorial, pass `--gui-capture BUNDLE` to use the
saved starting and fitted projects of a completed native run.

## Browser checks

`capture.py surfaces`, `checks/math_browser.py` and `checks/network_browser.py` drive a browser over a built site with
Playwright, which the pixi environment does not install. They write their reports to `_build-checks/`.

## Icons

Workflow symbols use the same EasyDiffraction font as the app. Use `:ed-project:` in Markdown or
`ed/project` in navigation. The `ed-solid`, `ed-light` and `ed-tech` prefixes select a specific
family. Other Font Awesome glyphs use `:fa5-name:` and `fa5/name`.
See [ADR-0014](adrs/0014-font-awesome-icons.md) and the icon sources in [enhantica/motif](https://github.com/enhantica/motif), synced by `pixi run motif-sync`.

### Tutorial notebook generation

Edit tutorial `.py` sources. Their generated `.ipynb` files are committed beside
them on the same branch, with no outputs or execution counts and sequential
cell IDs. The first cell installs `easydiffraction` from the preview index if
needed and prepares the project in Colab. Regenerate them with:

```console
pixi run python website/prepare_notebooks.py
```

`pixi run notebook-convert` and the public docs build use the same converter.
A lesson page opens its notebook in Google Colab, from the published site's files on GitHub, or downloads it for Jupyter.
The release build pins the setup cell to the same EasyDiffraction version used for the notebook's results.
