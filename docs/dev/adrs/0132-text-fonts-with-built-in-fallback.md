# 0132. Text fonts with built-in fallback

- **Status:** Accepted
- **Date:** 2026-12-07
- **Implementation:** ✅ Implemented
- **Priority:** High
- **Forward constraint (binding on new features):** Every character the app displays must have a
  glyph in the bundled face that draws it.

## Context

PT Sans and PT Mono lack Greek letters and scientific symbols the app displays. Qt's runtime
fallback could pick a different system font on each platform. On macOS, where the app uses
FreeType ([ADR-0015](0015-edi-app-stack.md#10-text-rendering-and-fonts)), startup warned
“Failed to create FreeType font engine.”

## Decision

Ship Edi Sans and Edi Mono. The generator (`tools/fonts/build_fallback_fonts.py`) keeps the PT
outlines and advances. Edi Sans uses the matching Noto Sans Regular, Bold, Italic or Bold Italic
for missing glyphs. It takes any remaining symbols from Noto Sans Mono at the same weight. The
Mono release has upright faces, so the generator slants those symbols to match PT in italic
text. Edi Mono takes missing glyphs from Noto Sans Mono Regular.

Noto Sans Mono draws its arrows well below the minus and thinner. Edi Sans centres every one of them on its own
minus, and the generator draws ← ↑ → ↓ ↔ ↕ itself, along the donor's length with the minus's stroke. The other added
operators already sit near the minus and are taken as they are.

The large project name and empty states use the Light and ExtraLight derivatives of Noto Sans.
They have distinct family names and explicit weights so that Qt selects the intended physical
face. They draw missing scientific glyphs from Noto Sans Mono at the same weight. Measurements
use the face that draws the displayed text.

Turn off font merging and resolve the selected face before shaping text. Uncovered characters
draw as the bundled face's missing-glyph box. The project name stays intact and the field explains
the boxes when they appear. Assistant math uses the bundled text faces and the Edi Formula
faces derived from XITS. The renamed formula faces avoid matching an installed copy of XITS.
Math drawing and measurement check coverage in the final styled face, then try the bundled
math face at the requested style and in Regular. The parser recognizes the same named
instructions regardless of the installed fonts.

The glyph census resolves QML bindings in the face that draws each placeholder. Native
placeholders can display returned text and forwarded errors from either Edi or Crysta. The
census checks both projects' C++ literals and the linked dictionary against ExtraLight so
messages added deeper in the call chain get the same coverage. User-entered text and filenames
can still contain characters outside the bundled coverage.
`pixi run --locked -e font-tools check-fallback-fonts` checks the committed files against their
source faces.

The SIL Open Font License reserves the original PT family names. The derived faces use new names,
and the PT and Noto licence texts ship with the app.

**Amended 2026-12-18:** every face is in the web app's main file, which GitHub refuses over 100 MB, and the 26.19
file reached 108 MB. The generator keeps only the characters edi and crysta show (`SHOWN` in the generator: Latin,
IPA, Greek, phonetic and Latin extensions, punctuation, super- and subscripts, arrows, the math, technical and
crystallography symbols, the mathematical letters the CIF dictionaries use, and the badges). Cyrillic, Greek
Extended and the other scripts no edi text uses are left out, so user text in them draws as the missing-glyph box.
The build packs only the faces the app loads, not the PT and Noto files they are built from. `tools/ci/web_size.py`
refuses edi's built-in fonts over 3.5 MB in the lint, and a main file over 100,000,000 bytes when the web app is
packed.

## Consequences

The derived font files are larger. When adding a symbol outside their coverage, add a source for
the glyph and regenerate the fonts with `pixi run --locked -e font-tools build-fallback-fonts`.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Use Noto for all text | Rejected because it changes the appearance of the whole interface. |
| Keep runtime substitutions | Rejected because Qt could still search system fonts. |
