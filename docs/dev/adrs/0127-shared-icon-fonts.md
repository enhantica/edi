# ADR-0127: Shared icon fonts for the app and website

**Status:** Accepted; implemented

The app and the website used Font Awesome 5.15.4 for interface icons
([ADR-0015](0015-edi-app-stack.md) and
[website ADR-0014](../../../website/adrs/0014-font-awesome-icons.md)).
EasyDiffraction adds Solid, Light and Technical drawings for the reviewed
interface and scientific concepts.

Keep the three families in one SVG catalogue. A semantic name has one fixed
codepoint in all three families. Generate desktop and web fonts from those
paths. QML references such as `ed:project` use the selected app family.
An explicit family prefix chooses a fixed face. Existing inherited controls
and explicitly named Font Awesome icons can still use the separate stock
faces. The Edi fonts contain only Edi names and codepoints. Roles that use the
same artwork point to one source glyph. Each toggle state that communicates a
different action or view resolves its own icon reference.
Crossed states derive from the normal state's outline at the same scale.
The builder cuts a narrow gap and adds a shared thin diagonal in font units.
The structure legend and the Atom sites table use the same atom glyph.
Pattern, Measured data, Meas vs calc, Evolution, Full range and Included range draw the same axis outline.
Their curves and marks fit inside the axes' visible bounds so the font
builder gives the axes the same height and stroke weight. The builder checks
the resulting axis contours across styles and the baseline weights of related
peak glyphs within each style.

The public site renders navigation and text icons through the same glyph map.
Zensical supplies the SVG container for layout, and its text uses a WOFF2
font. Exported HTML reports draw inline SVG paths generated from the same Solid
font so their charts can render offline. Rebuilding the icon assets updates
those paths without editing the report markup, site stylesheet or QML
references. The final review’s choices are materialized in the SVG catalogue.

The Start rocket sets the height of the visible outline in all three families.
The font builder centers each drawing and preserves its proportions within
one fixed-width cell. Wide shapes can use more horizontal room, up to 23 of
the 24 drawing units. This follows the sizing principle in the
[Font Awesome 5 design guidelines](https://docs-v5.fontawesome.com/web/use-kits/icon-design-guidelines).
Before tuning optical size, compare neighboring icons in their actual control.
Use the outline bounds and ink coverage to identify dense or sparse shapes.
Use a proportional glyph adjustment for the shapes that need it. Keep the
same font cell, alignment and control size. The workflow folder is denser,
while the flask and clipboard benefit from more room in their cells.

The Qt app uses three icon sizes, all defined in `Gui/Style/Sizes.qml`.
The application bar's workflow tabs use Large, matching the height of the
former Font Awesome tabs. Standard controls, group headings, status items
and view tabs use Medium. Table cells and chart legends use the same Medium
icons as sidebar headings. Disclosure arrows, selector indicators, sidebar
pins and dense inline indicators use Small. The fold chevron and group pin
use normalized Edi glyphs at that size. The fold chevron is a thin open
stroke, thinner in Solid than its other strokes, so the group's title icon
keeps the attention. The two pin outlines are slightly
larger within the Small glyph cell. The feedback strip also uses Edi glyphs so
all of its choices share a visible height. Text and control hit areas have
their own dimensions. Assistant header actions and dialog buttons use Medium.
The composer uses Small for the plain plus, Show actions eye, history
chevrons and Send arrow. The standard dialog footer uses shared role icons.
A button with an explicit action, such as Save, can use the icon for that action.

Peak profile, Background and Absorption keep their group glyphs in parameter
rows. Peak width coefficients use dimension arrows, Background Intensity uses
a point above a height arrow, and absorption coefficients use a beam entering
a sample with a minus to its right.

The bundled Font Awesome Regular face has a separate internal family name.
Inherited controls that request only the Solid family can then resolve their
Font Awesome ligatures and glyphs on platforms that group faces by family.
Stock selector arrows resolve the glyph codepoint directly.

## Where the set lives

The SVG catalogue, the glyph map, the builder and the built files live in
[enhantica/motif](https://github.com/enhantica/motif). edi keeps only what it
ships: the Qt fonts, the web fonts, the QML name map, the report's inline
paths and `website/icons.json` (each name's codepoint and Solid outline, for
the site and notebook builds).

`tools/motif/pin.json` names one motif commit and the SHA-256 of every file
taken from it. `pixi run motif-sync <commit>` fetches that commit, checks it,
and then replaces every copy and the pin together. `pixi run motif-check`,
part of lint, fails when a copy differs byte for byte from motif's build at
the pinned commit or when icon sources appear in edi. CI reads motif with the
same app key it uses for crysta; a fork's pull request cannot, so it compares
the copies with the pin's hashes only. An icon change is made in motif first and
reaches edi by moving the pin in an ordinary pull request. Names and
codepoints stay fixed, so references in QML, Markdown and the report do not
change when a drawing does.
