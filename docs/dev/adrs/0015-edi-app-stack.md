# ADR-0015 — The edi app: easydiffractionbeta's pages on one C++/QML host over gui-components

- **Status:** Accepted
- **Date:** 2026-09-27
- **Implementation:** 🟡 Partially implemented — the host, the view-model layer, the six pages with their Basic/Extras/Text sidebars, the rich-text
  report, the demo mode and the image comparator are built; the pattern chart is built (§6) and the structure view (§6); the expected image set and
  the CI job land with the task's gates
- **Priority:** High
- **Forward constraint (binding on new features):** a page member the app shows is a typed view-model
  member over a core call — never a `QVariant`/JSON bag, never a product rule written in `app/`; a sidebar
  group is one `.edi` category of the block (or a named non-category part); a selector offers the core's
  supported set for the block's type. New pages, groups and selectors follow the same shape.

**Amended 2026-10-24 ([ADR-0051](0051-names-and-numbers-from-the-dictionary.md)):** every label, selector value and number a page shows comes through the core's display
bridge from crysta's dictionary; no page or app table keeps a name or a rounding of its own.

## Context

edi needs a desktop app now and a web app later (ADR-0006) from one source tree (ADR-0009). The owner's
records of 2026-09-27 set its starting point: easydiffractionbeta v0.9.9 is the layout authority, its look is
to be reproduced as **similar**, and the app exposes what edi can do today — not what the Python-backed
original could. Three facts shape the decision:

- **The original's binding** (easydiffractionbeta at `ec1d04ee`) passes every editable value as a
  `Parameter(dict)` and whole data blocks as nested dicts/lists; one field edit emits `dataBlocksChanged` for
  the whole list and cascades into a recalculation, a CIF rebuild and a refresh of every table row
  (`Logic/Model.py:281-300`, `Logic/Connections.py:81-120`). That is the part not to repeat.
- **The base, gui-components v0.9.1** (`a573a969`, the renamed EasyApp): its QML ships as a Python wheel
  without a CMake build, its `qmldir` `module` lines do not match their import URIs, it reads Python-named
  context seams (`pySettingsPath`, `pyIsTestMode`), and parts of it need QtWebEngine, QtCharts, QtTest or
  QtMultimedia.
- **The existing decisions:** ADR-0005 (the base stays generic; edi injects), ADR-0006 (everything must also
  build for the web), ADR-0009 (one C++ product core, thin hosts).

## Decision

### 1. Sourcing and capabilities

1. **The pages.** The app ports easydiffractionbeta's page structure and layout — Home, Project, Structure
   (the original's Model), Experiment, Analysis, Report (the original's Summary) — onto edi's one C++ host.
   The Python backend is not ported; every proxy member is replaced by the typed contract of §2 below. The
   port may restructure or rename the QML while keeping the design (sizes, colours, fonts, spacing): edi's
   own design values sit in `app/qml/Style/AppSizes.qml`, each a multiple of the base's font size; colours
   and fonts come only from the base's `EaStyle` tokens.
2. **The base at a verified pin.** `cmake/EdiGuiBase.cmake` fetches gui-components at the full sha
   `7e48926fc0ff88df515b0865dc05a8f961226488` and declares its own QML modules under the upstream URIs
   (`EasyApplication.Gui.{Style,Globals,Logic,Animations,Elements,Components}`,
   `EasyApplication.Logic.Maintenance`) over an explicit file list. Upstream files are built byte-identical except the
   declared replacement seams: ParamTextField for parameter menu terminology and units (ADR-0029), TextInput for its
   focused colour, ToolTip for text wrapped at one width (owner, 2026-10-25), ProjectDescriptionDialog, Fonts for edi's font inventory (§10), Sizes for a sidebar width the app
   window sets (ADR-0017 §12), and Colors, ParamComboBox, TextField, TextArea and ListView for the text roles (ADR-0140), SideBar and SideBarColumn for their layers, and RadioButton for its dot and its disabled look (ADR-0017 §4); configuration refuses another commit or local changes under `src/`. The pinned
   commit is downloaded as GitHub's archive of it, checked against a committed SHA-256, with a message and a timeout (a
   git clone inside CMake could hang without a word). An offline copy (`EDI_GUI_COMPONENTS_SRC`) is a git clone at the
   pin with an unmodified `src/`, or any other copy whose `src/` files match a committed SHA-256 of the pinned tree.
   `tools/ci/app-build.sh` keeps the build identity of a configure that did not finish, so a rerun of the same identity
   continues in `build/app` instead of starting from nothing. The pinned commit is retained on gui-components' `ai-assistant-pointer`
   branch, which has no release tag yet; it stays fetchable as long as that branch keeps it in its history, and the
   archive and source-tree digests refuse any other content. Left out: the Plotly/WebEngine and
   QtCharts charts, `BasicReport` (WebEngine), `GuideWindow`/`GuideWindowContainer`, `JsonListModel`,
   `RemoteController` (QtTest + QtMultimedia) and `Plotting.js` (used only by the charts). The base's Logic
   scripts keep their qmldir entries, as the upstream qmldir declares them.
3. **Seams injected by the host.** The host sets `pySettingsPath` to a writable file URL under
   `QStandardPaths::AppConfigLocation` and `pyIsTestMode` to false. edi's own objects are registered QML
   types in module `edi.app` (`QML_ELEMENT` / `QML_SINGLETON`), never context properties, so `qmllint` checks
   every page binding. Every identity the user sees comes from `ApplicationInfo`.
4. **Examples.** The Project page lists every project of edi's CLI registry (`docs/user/cli/projects.yml`),
   in registry order, then the app's own X-ray example (`app/examples/pd-xray-cwl_lif`). Each is bundled into
   the app's resources without the scan data its `_sequential_fit.data_dir` names; configuration refuses when
   the registry and the project directories disagree. Opening one extracts it to a session temporary
   directory and opens it through `load_project`, like any project directory.
5. **Selectors offer only what edi supports.** Every category edi models whose type is selectable —
   `_peak_profile.function`, `_absorption.type`, `_background.type`, the `_scattering_source` items,
   `_fitting_mode.type`, `_minimizer.type`, `_minimizer.descent` — is a combo box offering exactly the core's
   supported set for the block's type; a one-value set is a one-entry combo. The experiment type's four axes
   are shown as disabled combo boxes: the type is read-only. Each selection writes through one core function
   (`edi/selectors.hpp`); the Python setters are unchanged, and where a rule is shared the core reproduces it
   under a parity check.
6. **What enters a project.** Structures and experiments enter only from `.edi` block files (the core's
   `load_structure_edi_file` / `load_experiment_edi_files`): the project format's schema is required, an
   experiment file must declare all four type axes and powder + bragg, a batch is checked whole before
   anything is added, and a project can hold several structures (ADR-0025). Opening a project directory keeps the loader's
   presence-tracked axes. Editability follows edi's library: what `import edi` lets a user set is editable;
   what it derives or does not let a user set is read-only.

### 2. The binding (normative)

The page → view-model contract is the packet's §3; its rules:

- **Typed.** No `QVariant`, `QVariantMap/Hash/List` or `QJson*` in any `Q_PROPERTY`, `Q_INVOKABLE`, signal
  or slot of `app/src/`; no `JSON.parse`/`JSON.stringify` and no `JsonListModel` in `app/qml/`. Collections
  are `QAbstractItemModel`s; objects are typed `QObject*`. *Closes:* the dict-shaped binding of §Context and
  untyped per-field reflection.
  The assistant's fixed-shape values (a draft's admission, a manual press's proof, the pending question and
  plan, the account) are typed value types (`app/src/assistant_values.hpp`). Three assistant values stay maps,
  as they are documents with no fixed shape: an activity's payload (`activityHumanDetails`), the work report
  (`workReportReceipt`, `captureWorkReport`) and the usage (`usage`, which the panel copies through JSON).
- **No product rule in the app.** Validation (`assign_value`), category presence and shown fields
  (`*_categories`), block text (`block_edi_text` via the save), crystal system, parameter paths
  (`parameter_entries`) and calculation are core calls; the app's own tables are presentation only (tiers,
  titles, icons, formatting). *Closes:* a second, drifting spelling of an edi rule.
- **One object per parameter.** One `ParameterItem` per shown core parameter; every view binds the same
  object; its path is the fit surface's identity path. *Closes:* views of one value disagreeing.
- **Fine-grained notification.** After a write the registry publishes, per parameter, only the fields whose
  core value changed; list models change by inserts and removals, neighbouring rows together, single-row
  moves and one `dataChanged` per changed row — never a reset, except when a project is opened, created or closed. Every edit is a
  request to the calculation worker (ADR-0020): the calculation runs off the GUI thread, and its dependents
  (the pattern, a shown Text tab, the report) update once, when it is published. A replaced project's model
  graph is freed before the open returns. Released QML items follow their normal event-loop deletion;
  opening a project does not globally drain unrelated deferred objects, whose callbacks may still be
  executing (ADR-0052). *Closes:* the whole-list cascade of §Context.
- **Writes through the core.** A value write is `edi::assign_value` — the Python setter's range rule and
  message; a refused write changes nothing and sets `lastError`.

### 3. Sidebars

Each sidebar group is exactly one `.edi` category of the block, instantiated from the block's category model: a group exists exactly when the core returns its category. Presence follows the block's
type (diffraction-lib's category compatibility at `0ffba46f` with edi's declared divergences) or what the block carries; a category's shown fields come from the per-profile field table in
`core/include/edi/categories.hpp`, never from the model's storage walk; a field outside the profile's set is hidden while fixed and kept while free — the sidebar shows it no longer, the Analysis
table does (ADR-0017 §5). A field the space group fixes or ties to another is shown disabled, with the value symmetry implies, and the Analysis table does not list it (ADR-0019). Peak asymmetry
belongs to the Peak group (without a subheading since ADR-0017 §5); the ADP columns belong to Atom sites. The named non-category parts are the block lists (Structures, Experiments), the Project
page's actions and the Analysis parameter table. Basic or Extras is a per-category presentation choice (`app/src/category_list_model.cpp`). The Text tab shows the file a save writes for the block,
byte for byte, or the writer's refusal; it is loaded only while shown. While a scan's dataset is shown, it shows that
dataset's block, with the values the pages show, though a save writes the scan's template (2026-10-17).

### 4. What E04's base gates mean now that gui-components is the maintained base

- **G03 (decoupled seams)** — upstream v0.9.1 is not decoupled. Met edi-side: the base is consumed
  byte-identical at a pinned sha, only edi's file list is built, edi injects through the base's existing
  seams, and every identity the user sees is edi's. ADR-0005's grep gate as spelled (`-e EasyApp`) matches
  every `EasyApplication` import and can never pass on the renamed base; the sha and byte-identity check plus
  the runtime identity assertion replace it (ADR-0005 amended).
- **G04 (QML gated)** — upstream has no QML gate. Met edi-side: `qmllint` and `qmlformat` over edi's QML;
  the base subset loads under the same zero-warning smoke, but its own lint findings are recorded, not gated —
  edi does not own them.
- **G01/G02** remain E07's (the CMake half is answered by §1.2; native charts and web-safe settings are not).

### 5. Recorded ADR-0006 gaps

The base's `Settings { location: … }` sites; `FolderDialog`/`FileDialog` behaviour on the web; the Text tab's
scratch-directory save (MEMFS in the browser, to be proven at E07).

### 6. Charts and 3D — Qt Graphs and Qt Quick 3D; the distributed app is GPLv3

conda-forge ships `qt6-graphs`, `qt6-quick3d` and `qt6-charts` 6.11.2 as GPL-3.0-only and `qt6-main` 6.11.2
as LGPL-3.0-only; edi's source is BSD-3 (ADR-0008). **The owner decided on 2026-09-29**: the app links Qt
Graphs for the pattern chart and Qt Quick 3D for the structure view, and the distributed app is a GPLv3 work.
edi's source stays BSD-3; the core, the Python package and the CLI link neither module. The app's licence
notice (`app/DISTRIBUTION-LICENSE.md`) says so, as `DEPENDENCIES.md` does. **Amended 2026-10-03 (owner):** the
About dialog's licence link opens that notice, bundled in the app, and the dialog carries no separate
"distributed under" sentence; its second link opens the bundled third-party notices. The notice's own links
(`COPYING`, `LICENSE`, `THIRD-PARTY-NOTICES`) open those bundled texts in the same viewer, resolved against the
notice's location, and nothing outside the bundled licence texts opens there. **Amended 2026-10-21 (owner):** the
About window has no tabs. It names the app's licences by their identifiers, `BSD-3-Clause` and `GPL-3.0-only`, each
opening its bundled text (`LICENSE`, `COPYING`) as plain text, and a *Third-party licences* link opens the table of
the components the build bundles (ADR-0017 §1). The notice stays bundled beside the app.

**Each surface lists only what it carries (owner, 2026-10-21).** `DEPENDENCIES.md` is the one list of third-party
components: a row per component and its licence, and a column for each surface (the desktop app, the web app, the
Python package and the command-line binary) saying whether it links, bundles or compiles the component in. The app
embeds the file and its About window lists the column of the build's own surface, desktop or web.
`tools/licences/sync.py` writes the rest from it: each `THIRD-PARTY-NOTICES` section's licence and use lines, and the
Python package's `licenses/`, one licence text per component of its column, with `pyproject.toml`'s `license-files`;
`--check` compares without writing. `THIRD-PARTY-NOTICES` keeps every licence text as its component distributes it.
A version that differs on one surface (the web build compiles Qt's own HarfBuzz) is written in that surface's cell.

The pattern chart is built on Qt Graphs (ADR-0017 §15, ADR-0020, ADR-0021). The structure view is built on Qt
Quick 3D, which the app now links (ADR-0017 §16, ADR-0022).

### 7. The comparison against Rust + Tauri 2 + TypeScript

The measurements were a dedicated measurement task. Both stacks build the same probe — Home and the Experiment page with the LBCO/HRPT
project and a 1D pattern chart — calling edi's core. Criteria: bundle size per platform and the web payload; cold and warm startup to the first
frame and to "LBCO/HRPT loaded"; plotting latency and frame rate for a 3000-point pattern; the web build from the same source; the licence and
obligations of every linked runtime component, including Qt's LGPL under static WASM linking; web/desktop reuse — the share of UI source common to
both builds; how the C++ core is called. rietx (`57d1cf5f`) is recorded as a data point (its committed `dist` is 680 KB). Every number in carries
its provenance; this decision stands until the owner rules on that table.

### 8. The report

The Report page shows a simple report as Qt rich text in a read-only text area — project information,
crystal data per structure, data collection per experiment, the fit — composed from the typed view-models
(presentation only, ADR-0009's per-surface amendment). No web view, no JavaScript, no plots. **Note for the
postponed report task:** the cross-surface direction is one core report model, a C++ HTML writer for the CLI
and export, and a `_report` category; it waits for crysta's visualisation.

### 9. Look and the UI test

`edi_app --demo <dir>` walks a compiled step table — the sixteen states of the owner's v0.9.9 screenshots on
the Co₂SiO₄/D20 example, then edi's capability states — clicking controls by `objectName` with synthesized
mouse events, waiting until two frames 100 ms apart are identical, and saving one image per state; a missing,
hidden or disabled control fails the run naming the step. The demo shows a fixed "demo" identity, so the
images do not change with each build. `edi_app_ui_compare` compares the produced images with **one**
committed set for every platform by SSIM on luminance (8×8 windows, 32×32 tiles; a tile below 0.90 or the
image below 0.98 fails; a missing or differently sized image fails). The committed images are edi's own
output — a labelled regression pin, never a claim that the look matches v0.9.9; that is the side-by-side
review in `docs/dev/design/app-design-inventory.md`.

The walk takes over half an hour, so `--demo-part <1-3>` plays a third of it, and the nightly plays the three parts on
different machines (`app_demo_1` to `app_demo_3` in `tools/ci/ci-shards.json`). Every step belongs to exactly one part,
a part begins only at a step that opens a project, and each begins with the same window size and light theme; a step
without a part stops the run with its name. A step without an expected image is played all the same: its image is kept
beside the others in `build/app/ui-other` to be looked at, and nothing compares it. Steps taken part way through a fit
save no image, as how far the fit came differs from run to run.

### 10. Text rendering and fonts

This section records how edi's app gets its text on screen, what went wrong on macOS during, and what was
decided. Every number cites its source.

#### The bundled fonts

The app draws text only with fonts it bundles:

| font | draws | bundled from |
| --- | --- | --- |
| Edi Sans Regular, Bold, Italic and Bold Italic | ordinary text | edi, `app/resources/fonts/PT_Sans` |
| Edi Mono Regular | the Text tabs and monospaced values | edi, `app/resources/fonts/PT_Mono` |
| Encode Sans Regular | the fit summary arrow | gui-components, `Resources/Fonts/Encode_Sans` |
| Edi Sans Light and ExtraLight | the project name and the large placeholder text | edi, `app/resources/fonts/Noto_Sans` |
| Baloo 2 Regular and SemiBold | the wordmark, on Home and in About | edi, `app/resources/fonts/Baloo_2` |
| Font Awesome 5 Free Solid | the icons | gui-components, `Resources/Fonts/FontAwesome` |

Nunito is no longer bundled.

edi's fonts carry their SIL Open Font License beside them (`OFL.txt`):

| file | source | sha256 |
| --- | --- | --- |
| `NotoSans-Regular.ttf` | `github.com/notofonts/notofonts.github.io`, `fonts/NotoSans/unhinted/ttf/` | `f3961a9cde016d41a4879aecda1474d3a36d6bf54fa0e4643de029cc2248b0e8` |
| `NotoSans-Light.ttf` | the same directory | `8897d5cba2567d06d437b1de90b65d37ea4c4b40db6b8979ea26d8789ce6e030` |
| `NotoSansMono-Regular.ttf` | the same repository, `fonts/NotoSansMono/unhinted/ttf/` | `87f8ce0522a6c99b743ee5fc75b4073cfdd575639119672828b7b9944b65b4f4` |
| `Baloo2-Regular.ttf` | `github.com/google/fonts`, `ofl/baloo2/Baloo2[wght].ttf` (`d47a6852…`), cut at weight 400 by fontTools' instancer | `d1b419a61ae4921e66451c53298881e63c7d0428b5335cea8fb479c05316d0cc` |
| `Baloo2-SemiBold.ttf` | the same file, cut at weight 600 | `31d32080e5820a78d90160f6816fe792b6ffaa659dd2af853bb785e9a26599db` |

The styled donors and the ExtraLight placeholder face are the unhinted TTFs from the official
[Noto Sans 2.015](https://github.com/notofonts/latin-greek-cyrillic/releases/tag/NotoSans-v2.015)
and [Noto Sans Mono 2.014](https://github.com/notofonts/latin-greek-cyrillic/releases/tag/NotoSansMono-v2.014)
releases.

How the app gets them:

- `cmake/EdiGuiBase.cmake` compiles the base's and edi's font files into the module resources under
  `/qt/qml/EasyApplication/Gui/Resources/Fonts`.
- edi builds its own `Style/Fonts.qml` (`app/qml/Base/Gui/Style/`) in place of the base's, the one base file it
  replaces. The base's file loads Encode Sans and Nunito, and a loader without its file warns. The base's
  font set is fixed in that file, which is upstream issue easyscience/gui-components#54; edi switches back to
  the base's `Fonts.qml`, `AboutDialog` and one-line name when the base can take them (enhantica/edi#87). edi's keeps
  every name the base's components read: `fontFamily` (Edi Sans), `monoFontFamily` (Edi Mono),
  `secondFontFamily` (Edi Sans ExtraLight for the large placeholders), `thirdFontFamily` (Baloo 2)
  and `iconsFamily`. Serving the new faces under the old files' paths instead would bundle each face once
  per path, because `rcc` embeds a file once for every path it is listed under (measured: 2.08 MB of
  generated source for one Noto Sans path, 4.15 MB for two).
- The host and the test runner make Edi Sans the application font before any QML loads
  (`engine_setup.cpp`, `use_design_font()`).

No QML or C++ names any other family. Without an application font, Qt falls back to its generic "Sans Serif".
Linux resolves that to a system font. macOS has no such family: Qt warned while resolving it, and the Qt
Quick Test tier failed on that warning.

#### Characters PT Sans and PT Mono lack

[ADR-0132](0132-text-fonts-with-built-in-fallback.md) records the font decision.

The macOS FreeType engine still warned at startup when Qt searched its font database with bundled
Noto substitutions. Edi Sans and Edi Mono put the missing outlines into each PT face at generation
time. The host sets `QFont::NoFontMerging` on the application font so Qt uses the selected face.

Edi Sans keeps the existing PT Sans glyphs and metrics in Regular, Bold, Italic and Bold Italic.
The added glyphs come from the matching Noto Sans style or from Noto Sans Mono at the same weight.
Edi Mono uses PT Mono and Noto Sans Mono Regular. The generator scales the added outlines and metrics to
the receiving face's units per em. The bundled mono sources share a 600-unit digit advance at
1000 units per em.

The original PT files come from the pinned gui-components source in `cmake/EdiGuiBase.cmake`.
The derived families use new names because the PT sources reserve their family names under the OFL.
The original PT and Noto licence texts are in `app/resources/fonts/licenses/` and ship with the app.

Run `pixi run --locked -e font-tools build-fallback-fonts` to regenerate the seven TTFs. The glyph
census checks the resulting files and the bundled icon fonts (ADR-0033, ADR-0125).

#### The wordmark

"easydiffraction" is drawn as the official logo lays it out (easyscience/assets-branding at `46ab481`,
`easydiffraction/source/EasyDiffraction-logo_lightmode_wfont.svg`): the logo mark, and beside it "easy" over
"diffraction" in Baloo 2. `Components/Wordmark.qml` draws it on Home and in About, with every measure a
fraction of the mark's visible diameter, as in the SVG:

| measure | fraction of the mark's diameter |
| --- | --- |
| the name's font size | 0.4309 |
| the gap between the mark and the name | 0.1094 |
| the baseline of "easy", below the mark's top | 0.3859 |
| the baseline of "diffraction", below the mark's top | 0.8198 |

- The SVG asks "easy" for weight 300, but Baloo 2 has none: its weight axis runs from 400 to 800, and the
  SVG imports only that range. So "easy" draws in Regular, as it does in the SVG, and "diffraction" in
  SemiBold.
- The mark keeps the logo's size from before the wordmark (owner, 2026-09-28): 5 units on Home, as in
  easydiffractionbeta, and 3.5 in About, as in the base's dialog. The version line starts at the name's x.
- The name stays live text, not an image, so the Home page can animate it later.
- edi's About dialog follows the base's `AboutDialog` section for section, with this wordmark in place of
  the base's one-line name, which that dialog cannot stack. Its licences link and footer follow
  easydiffractionbeta's: the repository's `DEPENDENCIES.md`, and "© 2019-2026" from the EasyDiffraction
  project's first year. edi carries its own `Fonts.qml`, About dialog
  and wordmark until the base can take them (upstream easyscience/gui-components#54; the switch back is
  enhantica/edi#87).
- There is no startup window. edi never showed the base's `SplashScreen` and no longer builds it.

#### Two layers: the font database and the font engine

Qt's font API (`QFont`, `font.family`, `font.weight`) is the same on every platform, but Qt delegates two
separate jobs to the platform:

| job | Linux | macOS | Windows |
| --- | --- | --- | --- |
| **database**: which file a family, weight and style request resolves to | fontconfig | CoreText | DirectWrite |
| **engine**: how a glyph is rasterized | FreeType | CoreText | DirectWrite |

The same QML can therefore select a different face, and draw it differently, on each platform.

#### The face-matching defect found on macOS

This defect was found with the fonts bundled before the owner's decision above. Nunito and Encode Sans have
since been replaced, and the rule it produced, selecting each face by its own loader's family and its style
name, now selects Baloo 2 SemiBold and Noto Sans Light.

**Symptom.** On macOS every one of the UI test's 42 images failed its tile threshold, while each whole image
still scored high:

- min tile 0.47–0.60, image 0.98–0.99 (for example 04-project-loaded 0.4744/0.9784, 01-home 0.5957/0.9934);
- identical to the decimal across the pre-fix app-macos CI run, the owner's M2 run at `f5c40d2`, and the M2
  run with `QT_QPA_PLATFORM=offscreen:fontengine=freetype`.

That last run changed nothing because the macOS offscreen plugin has no such option (see "Selecting FreeType, and where the tests run").

**Where it was.** Cropping the worst tiles located the defect. On Home they sit on the "easydiffraction"
wordmark: "easy" (Nunito Light, 56 px) rendered visibly heavier than on Linux, while "diffraction" (Nunito
SemiBold) matched.

**Cause.** The bundled non-Regular files carry two sets of names (read with `fc-query` from the files):

- a *typographic* family and style (name IDs 16/17), for example `Nunito` / `Light`;
- a *legacy* family and style (IDs 1/2), for example `Nunito Light` / `Regular`.

A request for "Nunito, weight Light" relies on the platform database grouping the faces by the typographic
names and matching the weight to a face. fontconfig does this, and CoreText resolved the same request to a
heavier face.

Encode Sans added a second instance of the same class. It is bundled only as Regular and Light, so the
placeholders' and project name's ExtraLight resolved to whatever each database thought nearest.

**Fix.** Each non-Regular face is selected by the family its own `FontLoader` registered on that platform
(`EaStyle.Fonts.nunitoLight.name`, …) and by its style name (`font.styleName: "Light"`), never by a weight. This
resolves to the one bundled file whether the database grouped the face under its typographic or its legacy
family. The wordmark, the placeholders, the project name and the Description rows' bold labels use it.

On Linux every loader reports the typographic family (`Nunito`, `Encode Sans`, `PT Sans`), so the other 41
images are unchanged. One pin did change, 04-project-loaded, where the project name now renders in the light
face the original v0.9.9 shows. Before, the base `TextInput`'s unfocused `font.bold: false` binding reset the
requested weight to Normal. The pin was re-blessed for that reason.

#### FreeType for users: the owner decision

The owner decided that the app renders text with Qt's FreeType engine on every platform, for users and
tests, after comparing on the M2 `edi_app` with and without
`-platform cocoa:fontengine=freetype`. Under FreeType, the toolbar and status-bar items, which are sized by
their text, shifted their spacing slightly, while the sidebar looked unchanged.

For users this means `fontengine=freetype` on the `cocoa` and `windows` platforms. Linux draws with FreeType
already.

The cost: macOS and Windows users lose the platform's native smoothing and glyph positioning, and text-sized
controls move by a few pixels.

#### Selecting FreeType, and where the tests run

In the host, and so in the demo, `select_freetype_engine()` completes `QT_QPA_PLATFORM` before the
QGuiApplication exists:

- the `cocoa` and `windows` platforms (the defaults on macOS and Windows) gain `fontengine=freetype`;
- Linux platforms render with FreeType already;
- a `-platform` argument, which outranks `QT_QPA_PLATFORM`, is kept as given.

Then `require_freetype_engine()` aborts on macOS and Windows unless the platform in use is `cocoa` or `windows`
and was started with `fontengine=freetype`. It reads only public settings: the platform name
(`QGuiApplication::platformName()`) and the platform specification the application started from. Qt has no
public call that names the font engine in use, and the app does not ship on Qt's private API for a
self-check (owner, 2026-09-28: private headers tie the build to one Qt version). So the check proves that
FreeType was requested of a platform that offers it. The UI test proves that FreeType renders, because it
compares the glyphs' pixels with the committed images.

Headless platforms limit where the tests can run. The evidence comes from conda-forge's osx-arm64
`qt6-main` 6.11.1 binaries (strings of the plugins) and from Linux runs of the same plugin sources:

- **offscreen** on macOS carries only the CoreText engine and accepts no font-engine option.
- **minimal** has FreeType, but its windows are never exposed, so Qt Quick renders no frames.

The two app gates are split by purpose:

- **The Qt test runner checks behaviour, not pixels, and runs on offscreen on every platform, macOS
  included.** It neither selects nor requires FreeType; on macOS offscreen its text uses CoreText, which no
  case measures. On cocoa, the CI Mac opened real windows that could not become active ("window not active
  after requestActivate()" for every test file), so the two cases that need keyboard or pointer focus failed
  (124 of 126, the app-macos run at edi `f6fc476`). On macOS offscreen the same tier passed 126 of 126.
- **The demo capture, which the UI test compares, draws as users see it, with FreeType.** It needs no
  keyboard focus: the demo sends its clicks straight to the window.

So on macOS the demo capture runs on **cocoa with FreeType**, in the CI Mac VM's logged-in desktop session
(owner, 2026-09-28). Three safeguards go with it:

- **Window session.** `tools/ci/app-platform.sh` stops the gate, naming the session it found, when there is
  no window session (`launchctl managername` ≠ `Aqua`). It never falls back to another platform.
- **Device-pixel ratio.** Cocoa renders at the Retina ratio (a 2560×1536 image on the owner's M2), so the demo
  pins the ratio to 1 by restarting itself once with `QT_SCALE_FACTOR` set to the inverse.
- **Fresh settings.** A demo capture or a test run reads and writes the base's settings (window geometry,
  preferences, theme, project location) in a fresh directory that lasts as long as the process. The owner's
  saved "Enable tool tips" had changed a captured image.

#### One text pipeline: render type and hinting

Two platform defaults would still make the same FreeType glyphs differ, so the app fixes both
(`use_design_font()`;, conductor seq=52):

- **Render type: Qt Quick's own** (`QQuickWindow::setTextRenderType(QtTextRendering)`, Qt Quick's default,
  stated so that no platform or environment default decides it). Qt Quick draws each glyph from a scalable
  distance field of its outline (Qt's documentation of `Text.QtRendering`), not from the platform's
  rasterization.
- **Hinting: none** (`QFont::PreferNoHinting` on the application font). Glyphs keep the shapes and advances
  the font designs, whatever the platform's hinting setting. Left to the platform, Linux takes fontconfig's
  slight hinting (the app environment's `10-hinting-slight.conf`; `fc-match -v` reports `hintstyle: 1`).

#### The Linux capture display

Linux captures the demo on an X display of its own, so Qt Quick draws through OpenGL as on a desktop and as
cocoa does on macOS (`tools/ci/app-platform.sh`):

- **Weston**'s headless backend runs a rootful **Xwayland** of the capture's size (1280×768). The app runs on it
  through `xcb`, and **Mesa's llvmpipe** draws its OpenGL. All three are conda-forge packages in the app
  environment (linux-64 only), so no system package is involved.
- The app cannot be a Wayland client of Weston itself: conda-forge's Mesa is built without the Wayland EGL
  platform (its `libEGL_mesa` reports "Wayland platform not built"; it has x11, xcb, gbm, surfaceless and
  device).
- conda-forge's only Weston (16.0.0) needs glibc 2.34, so `pixi.toml` declares `linux-64` with glibc 2.34
  (amended 2026-10-20: one platform per subdir, for every environment). The core and its wheels still build
  against the glibc 2.28 sysroot.
- The demo asks for 8 bits per colour channel. An EGL display can offer 16-bit RGB565 first: a Wayland probe
  on the host's own Mesa captured 32 red levels where the committed set had 255.

The offscreen platform the set was captured on before has only Qt Quick's **software** scene graph, and that
differed from a desktop in two ways:

- It cannot run shader effects. The base puts each popup's background under one (the Dialog, ComboBox popup
  and Menu under `ElevationEffect`, the ToolTip under `ToolTipShadow`), so the captured popups had no
  background.
- It rasterizes text natively instead of from distance fields.

Compared with that software-rendered set, the demo on the Xwayland display scores what the owner's M2 on
cocoa scored against it. The Linux column is (Mesa 26.2.3
llvmpipe, 8 bits per channel, the text pipeline above); the M2 column is the owner's run at edi `d6e44af`:

| image | M2, cocoa (min tile / image) | Linux, Xwayland + llvmpipe (min tile / image) |
| --- | --- | --- |
| 01-home | 0.8064 / 0.9961 | 0.8065 / 0.9961 |
| 06-model-space-group | 0.6119 / 0.9910 | 0.6120 / 0.9910 |
| 11-experiment-profile-shape | 0.6090 / 0.9876 | 0.6090 / 0.9876 |
| 16-summary-preferences | 0.5353 / 0.9730 | 0.5360 / 0.9736 |
| 17-experiment-profile-selector | 0.3714 / 0.9693 | 0.3710 / 0.9694 |

So the gap was on the reference side, and the set is now captured on the Xwayland display.

### 11. Supported platforms (amended 2026-10-19)

The desktop app runs on Linux (x86-64) and on macOS 14 or later (Apple silicon). The web app runs in a current
browser. The app uses one Qt release everywhere, the one the web build's kits pin (ADR-0023), and `wasm-toolchain`
refuses a different host Qt. conda-forge's `qt6-main` 6.11.2 for macOS depends on `moltenvk` 1.4, which is built
for macOS 14, so `pixi.toml` declares `osx-arm64` with macOS 14.0, as it declares `linux-64` with glibc 2.34
(amended 2026-10-20: one platform per subdir, for every environment, so no named platform has to match the host).
The core, its wheels and the CLI keep the 13.4 deployment target their own source needs.

## Consequences

- The pages bind typed members, so `qmllint` catches a missing member at build time, and one edit updates
  exactly the views of that value.
- The base is used as it is at its pin: fixing a base defect is an upstream change and a pin move, never an
  edi edit.
- The app shows only what edi models; a new capability becomes visible by adding its category or selector
  in the core and a group in the app.
- The base's per-field controls are heavy (each builds its own context menu), so rebuilding a page's groups
  on a project or experiment change costs about a second on the joint projects; keeping per-block group
  trees is the next step if that matters.
- The app links Qt Graphs, so the distributed app is a GPLv3 work (§6); the source stays BSD-3.

## Alternatives considered

- **Vendoring the base now** — that is E08's decision taken early; rejected.
- **The base's PySide wheel** — a Python host; rejected by ADR-0009.
- **Editing the base** — rejected by ADR-0005; a needed change goes upstream.
- **`setContextProperty` for edi objects** — defeats `qmllint`'s type checking; rejected.
- **Auto-generated per-field reflection instead of typed view-models** — untyped; rejected.
- **A web view for the report** — needs QtWebEngine, which the web build cannot have; rejected for §8.

The source-tree pin uses `edi_gui_tree_sha256`'s ordering of complete relative path strings. Sorting `pathlib.Path` objects instead orders directory components differently from CMake when a file and directory share a prefix (for example `Maintenance.py` and `Maintenance/Updater.qml`). The archive route is validated separately from the git-checkout route, so the pinned downloaded archive must pass the same CMake digest check.

## Original shared pointer pulse (2026-10-28)

The base pin advances from bfe8a386 to 10dc5828, the original shared
RemotePointer and its upstream ADR0003. Its minimum rectangle/center placement
remain fixed while Scale/Opacity Animators perform growth during the existing
pressDuration and relaxation during clickRelaxation; movement uses the original
position inputs with X/Y Animators. Color, opacity ranges, public calls and
original duration settings remain shared. Edi consumes those exact source bytes,
not an assistant-local copy or an edited fetched archive. The source/archive
digests were derived from the published immutable archive and compared with every
tracked src file. Render-thread benefit depends on the actual render loop and
does not establish that GUI blocking or all pointer hitching is fixed; native
consuming qualification follows the grouped build.

## Containers drawn through layers (2026-11-07)

The base pin advances from 10dc5828 to c61bcb85, which is the `edi` branch. In the web build on Windows, a clipped
item that crosses the edge of an enclosing clip loses its own clip, so rows scrolled out of a table and the content
of a folded group show outside their area. The shapes-app `wasm/prototype` pages reproduce it and found that content
drawn inside a layer keeps its clip. So the sidebar's scroll area, every list, and the tab views of the sidebar and
the main area draw through a layer, and so does every group box, folding or at rest (measured, the group boxes' own
layers cost no frame time and left text as sharp). The clips stay: Qt uses them for input as well as drawing, and edi's item
locator treats a clipping ancestor as one that hides what lies outside it.

On the Linux software renderer, frames cost about a third of what they did, since each layer is a cached texture
and a change in one area no longer redraws the others. On a GPU the gain is smaller and each layer costs one
texture's memory. Text drawn through a layer is not blurred at a scale of 1 or 1.25, and its glyphs are a little
heavier. No automated test sees the Windows fault: only a look at the web app on a Windows machine with a GPU shows
whether it is gone.

### No sidebar layers with the software painter (2026-12-16)

With Qt Quick's own software painter (`QT_QUICK_BACKEND=software`) these nested layers show old values. A value that
changes while its sidebar tab is hidden keeps its old picture when the tab returns, until something in it is drawn
again: after a fit run from the Extra tab, the Parameters table showed the values from before the fit. All four
containers (the sidebar's tab view, its scroll area, the group box and the list) must be without a layer to cure it.
They read `RenderingInfo.keepsLayers`, which is fixed at the start, and edi replaces the base's SideBar and
SideBarColumn for it. Redrawing a tab when it returns was tried and is not enough, since its tables take their new
values a little later.

This painter draws faster without them: over two replays each of two lessons, the median frame took 2.9 to 4.7 ms
instead of 4.5 to 6.9 ms. OpenGL, Mesa's software OpenGL and the web build keep the layers.

It may also leave rows of a folded group's table over the titles below, outside the group's clip. So a group that is
folded and at rest does not draw its content, with any painter: the content has the opacity 0 and stays as it is.

## Tooltip levels in the base (2026-11-07)

The base pin advances from c61bcb85 to 7e48926f, the `edi` branch. The base's globals hold the tooltip level (All,
Important or Off) and delay, and one function decides whether a tooltip may open. Every base element asks through its
tooltip's `requested` instead of binding `visible`. The design and its rules are edi's tooltip ADR.

The pin then advances to 0978228e, on the same branch. Base controls ask for their tooltip from a hover handler, which
reports hover on a disabled control too, so its tooltip can say why it is disabled. Combo boxes and spin boxes open
their tooltip, a guide opens through the level, and a group box keeps its layer at rest.

The pin then advances to 33a9870b. Buttons and menu items draw an icon from the icon font, standard dialog buttons take
the icon of their role (edi's popup checklist ADR), and a button, a text field and a disabled slider open their tooltip
from a hover handler.

The pin then advances to 0680ab0c. A slider's `toolTipText` is an input with the value as its default, so a caller's
text no longer replaces the reason a disabled slider shows.

The pin then advances to cc08d4e0. Buttons, combo boxes, text fields, list labels and sliders own their one tooltip
(edi's tooltip ADR, point 6): a caller gives the help, the full text and when it is shortened, and whether the control
explains itself, and a combo box or text field marked warned steps aside for the caller's warning.

The pin then advances to 1b3e5756. GroupButton is built on the custom Button, so it has that tooltip, a tooltip
created already asked for still waits its delay, and a slider asks for its value tooltip from its hover handler.

The pin then advances to 6acac2eb. A disabled table label opens its tooltip on hover, not only when its text is cut
short.

The pin then advances to e7e096ff. A click on a spin box's plus or minus button reports the change as the user's, as
Qt's own buttons do, so a caller that keeps the value on `valueModified` keeps it; and tooltips open after 1000 ms by
default.


#### Load-menu action and hint columns

`LoadMenuItem` reserves one shared action-label width before the grey hint, for Structure
and Experiment menus alike. The hint therefore starts at the same position for file,
folder and web choices. Both columns elide within the menu width; longer guidance uses
the existing tooltip rather than widening or overflowing the menu. No model-wide width
scan or imperative QML measurement is involved.

### Image and source-tag boundary repair

Save-image and download-image invokables accept the actual `QImage` carried by
Qt's grab result. They do not expose an untyped QVariant wrapper. Online-source
kind chips reuse the existing Examples `TagChip` record as a registered QML value
with label, glyph and theme colours; its invokable returns a typed list. Examples
and Preferences therefore share the tag shape instead of adding a dictionary
exception to the typed boundary. The existing icon values and tones are preserved.

The scan-refresh standalone test depends on the same explicitly app-qualified
app build as other app tests. A clean full verification must configure/build
before invoking that target, and a failed build must prevent it. The existing
no-build task dispatcher substitutes these scan executables after resolving their
real dependencies; it never invokes CMake from an orchestration-only witness.

The chips that a catalogue's rows draw side by side are a typed `TagChipRow` list,
each with its chips' places in the catalogue's `TagChip` list.

Catalogue facet choices also expose a typed `FacetOption` list with value and
title, retaining count text, sorting and filtering. ComboBoxMetrics observes its
typed QObject control's model notification internally rather than exporting a
QVariant model property. Its bounded native model sampling and role-change
filter remain the same; changing controls disconnects the old model observer.
Actual Qt controls exercise data changes, model replacement and disconnection.

The parameter table compares its two numeric width lists through a typed native
helper rather than serializing both as JSON. List order/length, zero and each
finite width remain exact; the previous JSON-null treatment of nonfinite interim
widths is preserved. The existing queued application of new widths is unchanged.

Load-menu decoration labels are excluded from the accessibility children; the
action text stays exposed and the format hint becomes its accessible description.
Qt 6.11.2's WebAssembly menu mapping sets the requested name as HTML `title`,
which loses to descendant text in the browser name computation. The actual 8f
browser AX tree proved that icon and hint text polluted that name despite the
explicit QML Accessible.name. The shared control now gives both desktop and web
one action name while preserving hint information as a description.
Upstream: [Qt WebAssembly accessibility implementation](https://github.com/qt/qtbase/blob/v6.11.2/src/plugins/platforms/wasm/qwasmaccessibility.cpp).
