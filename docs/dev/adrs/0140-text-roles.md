# 0140. Text roles

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ Implemented
- **Priority:** Medium
- **Forward constraint (binding on new features):** a text takes its colour from a text role of `EaStyle.Colors`;
  `tools/checks/text_colours.py` (run by `pixi run lint`) refuses a colour literal for text in `app/qml`.

## Context

Text colours were set per component from a few theme tokens and some literals, so the same kind of text had different
greys on different pages, and field titles, units and read-only values were too faint to read. The owner compared four
proposals on the app's own pages and chose option D on 2026-12-11.

## Decision

1. **One set of roles.** `EaStyle.Colors` has the roles, one value per theme, each with its light and dark values
   side by side (`lightText`, `darkText`) so a figure drawn for print takes the light ones in any theme; their two
   sizes are `EaStyle.Sizes.textPixelSize` and `textMinorPixelSize`, beside the font size they follow:

   | role | light | dark | size |
   |---|---|---|---|
   | primary and editable value | `#1a1a1a` | `#f2f2f2` | 14 px |
   | read-only value (a selector that cannot be written, Min, Max) | `#555555` | `#cccccc` | 14 px |
   | field title, table column header and row number | `#858585` | `#8f8f8f` | 13 px |
   | placeholder, at the size of the text typed in its field | `#858585` | `#8f8f8f` | 14 px |
   | s.u., hints and units | `#696969` | `#b1b1b1` | 13 px |
   | a note, description or status line in a dialog or group | `#696969` | `#b1b1b1` | 14 px |
   | status bar labels | `#696969` | `#b1b1b1` | 14 px |
   | disabled | `#c4c4c4` | `#5a5a5a` | |
   | fitted value (the one green) | `#4a7a1c` | `#c5e1a5` | |
   | link | `#0073ad` | `#4ec1ef` | |
   | text on a strong colour, on the accent, on a filled button | `#f5f5f5`, white, white | `#f5f5f5`, white, black | |
   | text on the fit progress bar's fill | black | black | |
   | an alert in the status bar (an update) | `#b52a2a` | `#ff9b9b` | |
   | highlight | `#FF5722` | `#FFAB91` | |

   The base's own text tokens (`themeForeground`, `themeForegroundMinor`, `themeForegroundDisabled`,
   `statusBarTextForeground`, `link`, `green`) are bound to the roles, so every component of the base follows them.
2. **Which role.** A value the user reads but cannot write, in a disabled or read-only field, cell or popup, takes the
   read-only role: the disabled colour is for a control with nothing to read (a button's text, an icon). Titles of
   fields wherever they are (popups, dialogs) take the title role, s.u. columns and hint notes the s.u. and hints role,
   both at the smaller size. A table's column headers and row numbers are titles too, in every table; its data columns,
   atom labels included, keep their value roles (the owner, 2026-12-12). A placeholder is in the title grey at the size
   of the text typed in its field (the owner, 2026-12-12). Every value on the Info tab, in its tables and fields, is
   read-only text in the read-only role, its headers and row numbers titles; a disabled field keeps the disabled
   colour (the owner, 2026-12-12). Every note, description, caption, unit and status line, in a dialog, popup, menu or
   group, takes this one secondary colour in each theme, not the primary or the title grey (the owner, 2026-12-21).
   The disabled grey is only for what is disabled: a page's empty-state message and the grey flask of an experiment
   of several datasets take the title grey, at least 3:1 on their backgrounds in both themes (the owner, 2026-12-12).
3. **Built in edi.** `Colors.qml`, `ParamComboBox.qml`, `TextField.qml`, `TextArea.qml` and `ListView.qml` (its
   empty-table note, a hint) join the base's files edi builds in their place ([ADR-0015](0015-edi-app-stack.md)); `AppColors` and `FigureColors` take their text colours from the roles.
4. **A check.** `tools/checks/text_colours.py` refuses a colour literal given to a Text's, Label's or text field's
   colour, on its own line or after the brace, or to a property named as a foreground, `textColor`, `labelColor`,
   `ink` or `fillInk`, declared or set, anywhere in `app/qml`; the roles' own values are written once,
   in the `lightText` and `darkText` maps of `Colors.qml`, and the app bar's and sidebar buttons' text follows them.

## Consequences

- Each kind of text has one colour and size in each theme, and changing one is one line.
- Chart colours are not text roles and are unchanged; nor are the Text tab's syntax colours, the tutorial callout
  header and the shared marker in `AppColors`, which option D has no role for.
- The base's Colors file is now edi's; a later base change to it is merged by hand.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| The roles in gui-components' own branch, with a pin move | Deferred: edi already builds a few of the base's style files in their place, and the roles need no change in the base's other files |
| Options A to C | Rejected by the owner: D keeps C's colours with the receding texts a size smaller |
