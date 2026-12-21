# 0149. The project record keeps the experiments' order

- **Status:** Accepted
- **Date:** 2026-12-19
- **Implementation:** ✅ Implemented
- **Priority:** Medium
- **Forward constraint (binding on new features):** a reader of a project folder orders its experiments by the
  project record, never by the file names; a new way to add, remove or arrange experiments changes the order the
  record writes and nothing else.

## Context

A project's experiments are its `experiments/*.edi` files (ADR-0052), read in the order crysta lists a folder's
members: by file name. The order the user gave them is not written anywhere, so it is lost on reopen. The Co₂SiO₄
HEiDi example adds its three datasets at 300 K, 55 K and 2.5 K, in that order, and reopens as 2.5 K, 300 K, 55 K,
because `heidi_2k5` sorts before `heidi_300k`. Its tutorial, its docs and the tests that read it as the user built it
disagree with the reopened project. The owner ruled on 2026-12-19 that `project.edi` records the order the user added
or arranged the experiments in and that a reopened project keeps it; as a new item of a saved file it gets this
decision first.

## Decision

1. **One loop in the project record.** `project.edi` carries the loop `_project_experiment.id`, one row per
   experiment of the project, in the project's order: the order the user added them in, changed only by the user
   arranging them. The ids are the experiments' names, the ones their datablocks carry. The loop follows `_metadata`
   and precedes `_su_format` (dictionary category `project_experiment`, input, order 15), so the record reads as the
   project's identity, its experiments, then its rules and views.

2. **A save writes it when the order is not the files' own.** The files alone give one order: each file's datasets
   together, the files by name. A save that writes the project record (edi's save, which writes every item it owns,
   and crysta's save of a project it holds) writes the loop from the project's experiments when their order differs
   from that one, replacing the loop the record carried, and drops the loop when it does not. So a project in the
   files' order, every project saved before this decision included, keeps its record byte for byte, as the saved
   files of a project that does not use a feature do elsewhere.

3. **Reading orders the experiments.** When a record carries the loop, the experiments it names come first, in the
   loop's order; experiments the folder holds that the loop does not name follow, in file order. The datasets of one
   experiment file stay together, in the file's order, and the file's place is its first named dataset's. An id the
   loop names that no file provides is reported once as a warning (`project.edi names the experiment '…', which the
   project does not hold`) and passed over, never refused: a file removed by hand must not make the project
   unopenable. A record without the loop keeps file order. Both readers of a project folder, crysta's and edi's,
   apply the same rule, and the Python package and the command line see the order through `Project.experiments`.

4. **Structures are not ordered.** `structures/*.edi` stay in file order: a structure is addressed by name wherever
   the user meets it (a linked structure's `structure_id`, the Structure view's selector), and no example or
   workflow depends on the order of two structures. If a need arises, it takes the same form, a `_project_structure.id`
   loop, never a different one.

## Consequences

- A `project.edi` gains the loop only once its experiments leave the files' order, so saved-text comparisons that
  freeze a project record in that order stand; of the bundled examples only HEiDi carries it (300 K, 55 K, 2.5 K),
  every other example being in its file order, which is its order today.
- crysta writes and reads the loop (its dictionary names the category, its record merge writes it, its loader orders
  by it), so edi's pin moves with the change; edi's loader orders by it too, so a project opened by either product
  shows the same experiments in the same order.
- A project edited by hand, with a file added or removed, still opens: an added file is appended, a removed file's
  row is a warning.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep file order and rename the files (`heidi_1_300k`, …) | Puts the order into names the user chose for something else; a dataset added later cannot take its place without renaming the others, and the names appear in every report. |
| An `_experiment.order` number in each experiment file | A property of the project written into the experiment's file; adding, removing or moving one experiment rewrites the numbers of the others, and a file copied into another project carries a meaningless number. |
| Listing experiment file stems instead of experiment ids | A file may hold several datasets (a scan's, ADR-0026); the user names and arranges datasets, so the ids are what the record should say. The file's place follows from its first named dataset. |
| Recording the structures' order too | Deferred: no example, tutorial or view depends on it (decision 4 names the form a later need takes). |
