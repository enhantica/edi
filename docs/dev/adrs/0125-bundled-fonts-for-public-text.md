# 0125. Bundled fonts for public text

- **Status:** Accepted
- **Date:** 2026-12-03
- **Implementation:** ✅ Implemented
- **Priority:** High
- **Forward constraint (binding on new features):** Authored app text uses glyphs in the bundled
  font chain for that text. Tutorial directions use the PT Sans separator or name the controls in words.

## Context

The legend and font registration rules are in [ADR-0033](0033-display-glyphs-from-bundled-fonts.md).
The right arrow in *Home → Tutorials* came from Noto Sans Mono and appeared lighter and smaller
than the surrounding PT Sans. Two other symbols in tutorial instructions had no bundled glyph.

## Decision

- PT Sans draws ordinary app text. Noto Sans supplies Greek letters, the superscript minus and
  subscripts that PT Sans lacks. Noto Sans Mono supplies the remaining dictionary symbols. PT Mono
  uses Noto Sans Mono for missing monospaced glyphs. Font Awesome 5 Solid supplies interface icons.
- In card prose, write **Home › Tutorials**. PT Sans contains the direction marks ‹ and › and the
  multiplication sign ×. In running text, write “from 122.19 to 2.15” for a change or state the two
  values in words. The status bar's numeric arrow uses Encode Sans. Name the control instead of
  printing an unsupported hand or braille symbol.
- Check the app's authored strings, including tutorial resources, labels, tooltips, the dictionary,
  and literals used to assemble messages, reports and table text at run time. The check reads the
  actual bundled font character maps. It also checks that the tutorial's direction arrow does not fall
  back from PT Sans. App CI runs `pixi run --skip-deps display-glyphs-check` with the built app's font
  sources available. The [public text rules](../../../CONTRIBUTING.md#public-text) apply the same
  rule to contributions.

## Consequences

When adding an authored glyph, update the source census with `tools/checks/display_glyphs.py --write`
and check the relevant rendered text. The census covers text supplied by the app. A project name
or other imported text can contain characters outside that inventory.
