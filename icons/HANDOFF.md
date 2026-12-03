# EasyDiffraction icon work handoff

The work is on `enhantica/edi`'s `motif-icon-fonts` branch, based on edi dev commit `32014577`. Its source of truth is the committed SVG catalogue. [ADR-0127](../docs/dev/adrs/0127-shared-icon-fonts.md) records the app and website design. [Website ADR-0014](../website/adrs/0014-font-awesome-icons.md) records the navigation convention.

## What the branch delivers

- The app offers Solid, Light and Technical in Preferences → Appearance. `ed:` follows the selected style, and `ed-solid:`, `ed-light:` and `ed-tech:` pin a style. Font Awesome remains available for stock controls and explicit references. The composer deliberately keeps its original plus, eye and Send up arrow.
- [Sizes.qml](../app/qml/Base/Gui/Style/Sizes.qml) defines the three app icon sizes. Large is for app-bar stages. Medium is for normal controls, group headings, table and selector symbols, and chart legends. Small is for pins, disclosure and dense controls. The folder, flask, clipboard, pins and close cross were balanced inside their assigned size.
- Sidebar, table and chart uses share glyphs where they express the same thing. Linked structures use Structure. Background estimation uses Background. The included-range toggle shares its state icons across chart contexts and the report. Mark peaks uses the flag with its derived crossed state, and the k-vector search group has a larger lens and arrow. Append buttons use the circled plus to match the circled remove action.
- Meas vs calc uses option A with four dots near a thin diagonal. Measured data uses the same axes and a scatter without a diagonal. Peak profile, Background and Absorption retain their group glyphs in Analysis, with separate parameter glyphs for peak width, background intensity and absorption with a minus on the right.
- The assistant account picker uses the plug for Connect, with Medium sign-out icons and concentric radio indicators. Header and composer controls use the shared sizes. Standard dialog footer roles use the shared cross, discard and confirmation glyphs. The shared empty-tab message is rendered by [WorkflowPage.qml](../app/qml/Components/WorkflowPage.qml).
- Website navigation and headings use the shared artwork. The documentation sidebar puts SVGs, font glyphs and empty spaces in the same leading column so labels align at each visual nesting level. Exported HTML reports use paths from the Solid font for offline rendering.

## Editing the artwork

1. Edit the source in [ed-solid](ed-solid), [ed-light](ed-light) or [ed-tech](ed-tech). Keep names and private-use codepoints stable in [glyphs.json](glyphs.json). Use `same_as` for artwork shared by multiple roles and `slash_of` for a crossed state derived from its base glyph.
2. Keep any source provenance in [artwork-sources.json](artwork-sources.json). Light and Technical intentionally share most outlines. Technical changes the drawing where it has a useful scientific counterpart, such as a beam for Absorption or a lattice for Space group. Compare equivalent marks after font normalization and at the size used by the control.
3. Rebuild with the commands in [README.md](README.md). [The builder](../tools/icons/build.py) produces the Qt TTFs, website WOFF2s, QML resolver map and exported report paths. Edit source SVGs or bindings to make artwork changes. Rebuild the desktop app to refresh its embedded resources.
4. App references resolve in [Fonts.qml](../app/qml/Base/Gui/Style/Fonts.qml). The website sidebar uses [nav-item.html](../website/surfaces/overrides/partials/nav-item.html) and [site-components.css](../website/surfaces/docs/assets/site-components.css). Report paths and toolbar state are in [report.js](../data/report/report.js).

## Line-weight verification

- The audit rasterized each entry in `icons/glyphs.json` in all three families at the three default-size pixel sizes derived from `Sizes.qml`. Side-by-side sheets were reviewed from the compiled outlines. Font inspection matched the TTF and WOFF2 codepoints, metrics and outlines and verified the shared slash on every derived off state. Comparing the compiled Light and Technical contours by codepoint found 15 named glyphs with distinct Technical outlines, including the derived crossed Magnetic moments. The Light Space group satellite uses the exact Solid silhouette and panel openings. Openings in the body and dish give Light its outline treatment. The dish uses the earlier Light opening and keeps the small round antenna tip from Solid. The icon builder checks that Light preserves the Solid contours and has both openings. Technical keeps the lattice drawing. The sheets use Linux rendering, so platform-specific antialiasing can look different.
- Pattern, Measured data, Meas vs calc, Evolution, Full range and Included range have identical compiled axes across the families. The Meas vs calc diagonal is deliberately thinner than those axes. The Solid Structure contributions glyph fills only the overlap of its two curves. Light and Technical use outlines. The peak baselines were checked within each style. The Solid mixed-peak baseline was brought into line with its peers while retaining the distinct curve and plus mark.
- The icon builder checks the compiled chart axes and peak baselines after sizing. It rejects a changed axis weight, a shortened axis and the former heavier Solid mixed-peak baseline. The same build also verifies that all expected source glyphs exist and that the generated app and web assets are current.
- The local site build and Chromium screenshot checks covered Application → Start here and Experiment → Background on desktop and in the mobile drawer. The browser check measures icon slots and label offsets and rejects a missing slot. For a built site, run `python website/checks/tab_icons_browser.py --output /absolute/path/to/screenshots` with Playwright for Chromium, or add `--browser safari` with a configured Safari WebDriver. This checks live documentation navigation. The embedded application screenshots are documented captures from earlier app builds.

## Verification commands

The icon reproducibility check, repository lint, local site build and native `edi_app` build passed. An offscreen Qt smoke check resolved every glyph name in every family through the QML font resolver.

```sh
python tools/icons/build.py --check
pixi run --frozen lint
pixi run --frozen site-build --no-notebooks
pixi run --frozen -e app app-build
```

The icon builder environment is defined by [requirements.txt](../tools/icons/requirements.txt). For offline website verification, pass `--github-releases` a local release JSON fixture. The site build can refresh generated reference Markdown and link data when the local scientific dictionary differs. Inspect the worktree before staging so those generated changes do not enter an icon-only commit.
