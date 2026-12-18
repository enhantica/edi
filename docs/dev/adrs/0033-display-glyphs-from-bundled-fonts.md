# Display glyphs from bundled fonts

Status: Accepted

**Amended 2026-10-24 ([ADR-0051](0051-names-and-numbers-from-the-dictionary.md)):** the census also reads every name
crysta's dictionary gives the pages (titles, labels, units, option names), since those reach the screen at run time.

**Amended 2026-11-09:** Noto Sans Mono follows Noto Sans behind PT Sans, for the symbols only it has (⊥ and the angle
brackets of ⟨j0⟩ in the dictionary's magnetic names).

**Amended 2026-12-03:** [ADR-0125](0125-bundled-fonts-for-public-text.md) adds the public text rule and
extends the glyph check to tutorial prose and authored report scripts.

**Amended 2026-12-07:** Edi Sans and Edi Mono carry the fallback glyphs in the bundled text faces
(ADR-0015 §10). The Wyckoff list uses Edi Sans.
**Amended 2026-12-14:** the census also covers icons. Every icon name the sources spell (`ed:…`, `fa-solid:…`,
a bar button's `iconName`) is resolved as `Fonts.icon()` resolves it, and its code point must be in each face that
can draw it: all three ED Icons faces for an `ed:` name, since the icon style is a preference, else Font Awesome 5
Solid. An item drawing a resolved icon must also take that icon's family and style, so no icon reaches the
platform's font fallback. Icon names built at run time are not seen by the check.

## Context

The app bundles its fonts so text looks the same on every platform (ADR-0015 §10): PT Sans and
PT Mono for text, Noto Sans and Noto Sans Mono substituted behind them for the characters they
lack, and Font Awesome 5 Solid for icons. When the font drawing a character has no glyph for it,
Qt searches the platform's fonts. On macOS that search goes through FreeType and logs "Failed to
create FreeType font engine" once per face it tries, and the glyph it finds differs from one
platform to the next.

Three places reached the platform this way. The Wyckoff position list showed thirds, sixths and
eighths, which PT Sans does not have. The legends drew their marks as box-drawing characters and a
black circle, which no bundled font in the PT Sans chain has. And the parameter table measured its
free column's arrow with a `TextMetrics` whose font named only the icon family, so Qt resolved a
face without the glyph and went looking for it, although the arrow itself drew correctly.

## Decision

1. Every character the app displays exists in the bundled font that draws it, at the face it is
   drawn with. No text depends on a platform font. A list or label that needs a character its
   default font lacks names a bundled font that has it; the Wyckoff list is drawn in Noto Sans.
2. Legend marks are never characters of a text font. A pattern series' mark is a drawn line in
   the series' colour and width, and a structure's Bragg ticks are a drawn vertical line; the
   legend model carries the shape (`line` or `tick`) and the width, and `IconLine` draws it, so
   the marks look the same on desktop and on the web. The structure view's legend shows each
   element with the atom icon the Atom sites table shows, in the element's colour for the
   selected scheme.
3. A text or font metrics object that measures an icon copies its font from the item that draws
   the icon (`font: arrow.font`), never builds one from the family name alone.

## Consequences

`pixi run display-glyphs-check` reads the glyph maps of the bundled fonts and runs as part of app
verification and CI. The check fails if a font file is unavailable, an authored character has no glyph in the font
chain that draws it, the census is stale, or an icon is measured using a separately built font. It checks printable
ASCII in every bundled text face and records other characters with their source sites, drawing face and weight
in `data/display-glyphs.json`. Font exceptions, such as the Encode Sans status arrow, are named in the check.
After changing authored text, use `python tools/checks/display_glyphs.py --write` with the app build's sources
present to refresh the census. The app's display-font tests (`test_display_fonts`, `test_bundled_display_fonts`)
also check the rule.

A new character in a displayed string needs either a bundled font that has it or a new census
entry naming the font that draws it, and a new legend mark needs a shape, not a glyph.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Keep the legend glyphs and draw them in Noto Sans Mono | Rejected: that font's black circle is much smaller than the dot drawn before, and the marks would still depend on font metrics |
| A drawn filled circle for each element | Replaced by the atom icon, so the legend matches the Atom sites table |
| Bundle a symbol font for the legend marks | Rejected: another font to load for four marks that are simpler as shapes |
| Accept the platform fallback | Rejected: the glyphs differ by platform and macOS logs a warning for each face tried |

The check decodes each C++ string token to bytes before joining adjacent tokens and decoding UTF-8.
A UTF-8 glyph may span tokens or intervening comments. The tool also reads JavaScript escapes, JSON strings,
and HTML character references. The source-site census changes with the authored text. The independent font hashes
and glyph ranges are pinned to the bundled files. A CMake source override must supply those same font files.
