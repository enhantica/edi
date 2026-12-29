# 0172. One list of choices per table

- **Status:** Accepted
- **Built:** partly
- **Date:** 2026-12-29
- **Decided by:** the owner
- **Kind:** rule
- **Read when:** you add a table whose rows pick a parameter, a structure or another item of the project, or a list that
  grows with the project
- **Theme:** app interface
- **Also under:** none
- **Binds:** `app/src/shared_options.hpp`, `app/src/table_work.hpp`, `app/qml/Components/SearchableComboBox.qml`,
  `app/qml/Components/StructureSelector.qml`
- **Check:** `tableRowsCostTheSameInALargeProject` in `app/tests/scan_save_tests.cpp`
- **Replaces:** none

Built for Aliases, Linked structures and Preferred orientations. The other tables follow.

## Rule

1. The rows of a table share one list of choices, `SharedOptions`. The table's model owns it. No row makes, copies or
   filters a list of its own.
2. The names in the list are known at once. A row finds its place in them by the list's index, never by a search.
3. An entry's text, and why it cannot be chosen, are made when they are first asked for and kept until they change. A
   closed picker asks for its own entry only.
4. What only one row allows or refuses is said by that row for the entry shown, as Preferred orientations does for its
   own structure. It never makes the list again.
5. A parameter is found by its name through `ProjectViewModel::parameterNamed`. It keeps one index of the project, made
   again after a change of the project and only when asked.
6. A change of values keeps the list. A change of names replaces it. A changed text or refusal is announced for its
   entries.
7. `table_work()` counts the rows made, the texts and refusals made, the names asked for and the names gone through. Work
   of these kinds in a new place is counted there. A test compares a small project with a large one: the counts per row
   stay the same.

## Why

A project of 1000 parameters gave every alias row two lists of 1000 texts, each text found by going through all the
parameters: about two million steps for a row whose list nobody had opened. Linked structures asked for every structure,
at every change, whether it may be linked.

| Rejected | Because |
|---|---|
| A list per row, made when the row's list opens | Opening each row's list costs the whole project again |
| The list as a JavaScript array on the page | Every picker copies the array when it takes it |
| An index kept up to date by each edit | An edit that forgets it leaves a wrong name; making it again costs one pass |
| A time limit as the test | It depends on the computer |
