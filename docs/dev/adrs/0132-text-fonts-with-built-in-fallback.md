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
outlines and advances. For missing code points, Edi Sans takes glyphs from Noto Sans and then
Noto Sans Mono. Edi Mono takes its missing glyphs from Noto Sans Mono. Turn off font merging so
each platform draws the same bundled glyphs without using a system font. The glyph census fails
when an authored display character is missing from the face that draws it.

The SIL Open Font License reserves the original PT family names. The derived faces use new names,
and the PT and Noto licence texts ship with the app.

## Consequences

The derived font files are larger. When adding a symbol outside their coverage, add a source for
the glyph and regenerate the fonts with `pixi run --locked -e font-tools build-fallback-fonts`.

## Alternatives considered

| Alternative | Verdict |
|---|---|
| Use Noto for all text | Rejected because it changes the appearance of the whole interface. |
| Keep runtime substitutions | Rejected because Qt could still search system fonts. |
