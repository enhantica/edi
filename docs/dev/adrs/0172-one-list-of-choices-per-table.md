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
  `app/qml/Components/StructureSelector.qml`, `core/include/edi/selectors.hpp`
- **Check:** `tableRowsCostTheSameInALargeProject`, `linkedStructureRefusalsArePreparedOnce` and
  `openSearchFollowsTheList` in `app/tests/scan_save_tests.cpp`
- **Replaces:** none

Built for Aliases, Linked structures and Preferred orientations. The other tables follow.

## Rule

1. The rows of a table share one list of choices, `SharedOptions`. The table's model owns it. No row makes, copies,
   filters or measures a list of its own.
2. The names in the list are known at once. A row finds its place in them by the list's index, never by a search.
3. An entry's text, and why it cannot be chosen, are made when they are first asked for and kept until they change. A
   closed picker asks for its own entry's text only. A refusal is no role of the list, as a list reads every role of an
   entry it touches: a shown entry asks for it by name.
4. The width of the list is measured when a list first opens, once for a role and a font, for every row.
5. What the refusals need is prepared once for the whole list when the first one is asked for, as `edi::LinkRefusals`
   does. No entry converts the project.
6. What only one row allows or refuses is said by that row for the entry shown, as Preferred orientations does for its
   own structure. It never makes the list again.
7. A parameter is found by its name through `ProjectViewModel::parameterNamed`. It keeps one index of the project, made
   again after a change of the project and only when asked.
8. A change lets go of what depends on it, and of nothing else:

   | Change | Names and index | Texts | Width | Refusals |
   |---|---|---|---|---|
   | a value | kept | kept | kept | asked again for Linked structures |
   | an entry's label | kept | that entry's | measured again | kept |
   | parameters replaced under the same names | kept | made again | measured again | kept |
   | the names, or their order | made again | made again | measured again | asked again |

9. An open list follows each change of its names or texts: the search is made again, and so are the order, the height
   and the line that nothing was found. The typed text stays. A choice is an entry's name, never its place.
10. The work a table may do for the same rows on screen:

    | Step | Work |
    |---|---|
    | unfolding, scrolling | the rows shown |
    | first opening, a search | the choices, never the rest of the project |
    | opening again on any row | the entries shown |
    | a change of a value | the entries shown, and the project once |

11. `table_work()` counts this where it is done: rows made, entries made, read and measured, links checked, names asked
    for and gone through. Work of these kinds in a new place is counted there. The test keeps the rows on screen and
    lets the choices and the project grow apart.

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
