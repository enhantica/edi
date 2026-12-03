# EasyDiffraction icons

The three SVG directories are the sources for the app and public site. The same
name and private-use codepoint identify an icon in every Edi family. The artwork
can change without renaming the icon or moving its codepoint.

The [branch handoff](HANDOFF.md) records the design decisions and verification.

## Rebuild

From the repository root:

```sh
python -m venv .venv-icons
. .venv-icons/bin/activate
python -m pip install -r tools/icons/requirements.txt
python tools/icons/build.py
python tools/icons/build.py --check
```

Edit the SVG for each changed family before running the build. The outputs are
`app/resources/fonts/Icons/*.ttf` for Qt and
`website/surfaces/docs/assets/gui-icons/*.woff2` for Zensical. The build also
writes the QML lookup from the name and codepoint map. When only artwork changes,
that lookup stays the same. Rebuild the app to embed the new fonts. Run
`pixi run site-build` to publish the updated web fonts with the existing pages.

Add a new icon by adding its SVG to all three families and appending an unused
codepoint to `glyphs.json`. Keep published codepoints when changing drawings.
For a role that shares an icon, set its `same_as` to the canonical name in
`glyphs.json`. Both codepoints will then use the same SVG in every family.
For a crossed state, set `slash_of` to the canonical uncrossed artwork name.
The builder adds the same thin slash after sizing the original outline.
Use a 24 px viewBox and a single foreground colour. The build expands strokes
and clip paths into monochrome contours. The builder centers the visible
outline and scales it to the Start rocket’s height within a fixed-width cell.
Wide drawings can use up to 23 of the 24 drawing units. The assistant spinner font keeps its arc. The app's animated SVG remains available for its working indicator.
Use `optical_scale` in the glyph map when a dense shape needs slightly less
visible area within its standard icon cell.

## Use

In QML controls with `fontIcon`, `ed:project` follows **Preferences →
Appearance → Icon style**. Use `ed-solid:project`, `ed-light:project`, or
`ed-tech:project` to choose a specific family. `fa-solid:archive` and
`fa-regular:folder` select the original Font Awesome faces. The Regular face
covers a smaller set, so a missing Regular glyph uses Solid. Its internal
family is `ED Stock Icons` so inherited Solid controls always select the
Solid face.

In website Markdown, `:ed-project:` uses the site default, Edi Solid. Use
`:ed-light-project:` or `:ed-tech-project:` for explicit weights. Page icons
use paths such as `ed/project`. The theme wrappers contain only the glyph
codepoint. Rendering uses the webfont.

Third-party sources and notices are in [artwork-sources.json](artwork-sources.json)
and [licenses/](licenses/). Font Awesome Free 5.15.4 Solid comes from the pinned
GUI components and Regular comes from the
[official 5.15.4 release](https://github.com/FortAwesome/Font-Awesome/tree/5.15.4/otfs).
