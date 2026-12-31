# 0105. Declared columns

- **Status:** Accepted
- **Date:** 2026-11-26
- **Implementation:** 🟡 Partially implemented — the kind tables whose texts are model roles or put together from them;
  a few short tables with selectors are still measured from their rows
- **Priority:** Medium
- **Forward constraint (binding on new features):** a new sidebar table declares a kind for every column and, for each
  text column, the model role or the function of the row it shows (`DataTable.columnTexts`); a column that cannot name
  one says why in a comment.

## Context

ADR-0103 decision 4 gives every sidebar table its columns' kinds, and rule T5 sizes a number by its kind, never by its
values. Text columns were still measured by making every row of the model beside the view and reading its cells. A
table inside a folded group, which is made on its first open, did that measuring on the open: 111 to 295 ms, and a
width that the sidebar learned only then (Structure 605 to 615 px on the moments).

## Decision

1. A column's width need comes from its kind and the fonts: the row number from the row count, a mark and a control by
   their fixed boxes, a number by its kind's typical value, a unit by the widest unit. A header wider than that wins.
2. A text column names the model role it shows, plain or as an input (`{role, edited: true}`, measured in the bold an
   edit takes with room for the caret). Its width is the widest value of that role read from the model, with the cell
   margins. No row is made for it. A model over 1000 rows is read for its first 200, as before. A text put together from
   roles (a Wyckoff position with its multiplicity) is named by a function of the row in the role's place. A text with
   icons (a parameter's name) or with a list's arrow is a function that gives the pieces of the line, as IconLine takes
   them: their widths come from the fonts and the pieces' set widths. `{role, bare: true}` is a cell that draws its text
   without the cell margins (Fit start).
3. When every column of a table is answered by 1 or 2, the table reads nothing else: its widths are known while its
   group is folded or its page hidden, a changed row reads only the model, and a first unfold changes no width. Where a
   wider name narrows the other columns, a changed text's width comes a second after the last change.
4. A table with one column that names no text keeps the row measure for all of them, and none of its declared texts is
   read. Today: Examples, Aliases, Linked structures, Magnetic form factors, Excluded regions on a single
   crystal, and the generated category tables with a selector, a flag or a parameter's name. The Analysis parameter
   table names its texts and keeps its own rule for which columns it shows; it takes its columns with its new width, so
   no painted frame has the one without the other.
5. Kinds say what a column holds: a user's id or label is a `name`, a fitted parameter a `value`, an icon-only column a
   `mark`, a long fixed text such as h k l a `text`.

6. Atom sites keeps the width of each row's text beside the model (`ColumnWidths`, `keepsWidths`). The model reads each
   row once for a column, and after that only the texts it says have changed. Every row counts, also in a table over 1000
   rows. Each text is measured as it is drawn: digits of equal width are not assumed. The other tables follow once this
   has proved itself.
   - The model's `rowTextsChanged` names the rows of each role with another text, whatever changed it: an edit, a fit, or
     the spelling that follows both later. The kept widths tell the table once for each change that puts
     one out of date (`ColumnWidths.revision`), and the table takes them all together (`DataTable.readNumbers`): texts,
     numbers, and by `widthsTaken` the type with its icon.
   - It takes them a second after the last of these changes, whoever asks, so also a longer name comes at rest here,
     and showing the table again takes nothing sooner. A calculation, a fit or a text still being typed holds them back;
     a focused field alone does not, since Return leaves the focus in it. In the other tables it does (ADR-0103). Only
     the first layout, another structure and another font take the widths at once.
   - The widest text is kept with its width, so asking for the type's column reads no row when no type changed.
   - A column only gains; it gets narrower when the table is laid out anew, for another structure or font.
   - Some passes still go over all rows, without reading or measuring a text: the model compares its rows with the new
     ones at each edit, looks for the rows of the changed parameters, and moves the kept numbers when a row comes or goes.
     The kept numbers of a column are searched for the widest only when the widest row went or has another text.

## Consequences

- Most kind tables make no row to size themselves, so opening their group costs only the rows it shows. Atom sites
  with 100 atoms made each row once more on its first open, which kept the window busy for four to seven seconds.
- A text column's width follows its model's texts; a cell that draws more than its role (an icon, a suffix) must not
  be declared, or its text is cut.
- The row measure stays for the tables in point 4, which are short; removing it there needs their icons and selectors
  declared.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Make the folded groups' contents at page load so they measure early | Rejected: the page switch cost that made them lazy comes back |
| A fixed width per text kind (twelve M for a name) | Rejected: wider than most names and still cuts a long one (T10) |
