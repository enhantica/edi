# 0149. Undo and redo: one history in the core

- **Status:** Accepted
- **Date:** 2026-12-20
- **Implementation:** 🟡 In progress
- **Priority:** High
- **Forward constraint (binding on new features):** a new `Edit` factory names the parts of the project it may change
  (its footprint), a new saved category joins a section of the history, and no page records an undo step of its own.

## Context

The app's Undo was a list of sixteen kinds of record in one view model. Each kind knew how to take back one sort of
edit, and each place that edited the project chose a kind and filled it. Sixty edits filled none, so they could not be
undone, and an Undo after one of them could put back a state that mixed two. Every record held only the state before
the edit, so there was no Redo.

A step also has to stay small. The measured patterns of a project can take tens of megabytes, and a fit of 248
parameters records 30 628 correlations, which take 26 MB as rows.

## Decision

1. **One history, in the core.** `edi::History` (`core/include/edi/history.hpp`) holds the undo steps, the redo steps
   and the revisions they lead between. It knows no Qt and calculates nothing. A step is named by its id, never by its
   place, which shifts when old steps go.
2. **A step holds both sides of what changed.** A project is kept in sections: its settings, its relations, its fit
   record, a structure's cell or sites, an experiment's background, and so on. Before an edit the sections it may change
   are copied. After it, those that did change are kept with both sides. Where only values changed in a section, the
   step holds those values and not the section. An edit that changed nothing makes no step.
   In a scan a step belongs to the template, whichever dataset is shown, and holds nothing of that dataset.
3. **An edit names its footprint.** `Edit` cannot be made without one. It is an upper bound: naming too much costs a
   copy of at most a few milliseconds, naming too little would lose a change. An edit that takes a bare value or row
   names the whole document, as the row does not know its owner. An edit that can turn a structure's axes (the choice of
   Crystal or Magnetic, a magnetic setting) also names the reflections, whose indices it carries.
4. **Structures and experiments have an identity.** It stays through a rename, a replaced content, a removal and a
   return, and is the same in every copy of the project. Two objects of one project never share it. It is not saved.
5. **Restoring refuses first, then writes.** A structure or an experiment must be there or not, as the step's other side
   says. Values are not compared, since a save rounds them. Everything that can fail is made before the first write.
6. **Undo never moves the project.** Its folder, its archive and its saved times are in no section, and a linked file is
   found from the folder the project is in now. Where a save copied a linked file, or wrote its data into the project,
   every step names the copy or the project too. Saving makes no step.
7. **Measured data is not kept for good.** Loading a first pattern can be undone, and Redo reads the file again, after
   checking that it is the same file. An edit that takes measured data out of the project, or replaces a scan's results,
   cannot be undone. The older steps stay, without what that edit changed. Of an experiment's part it changed, such as
   the instrument or the linked phases, they keep the values of the parameters it left alone, back to the first step
   that changed more than values there, such as the size model: the parameters before it are other ones. If a kept
   value then breaks a relation, all the changed parts go whole where that leaves more steps. The background and the
   scale a load estimated stay as the load left them. A changed part of a structure goes whole, since its symmetry ties
   the parameters. A fit it removes also leaves its marks on no parameter (ADR-0154). That is not a change of the
   parameters: the older steps keep their values and uncertainties and lose only the marks. The project asks before such
   an edit, not the button that starts it, so a menu, the assistant and a tutorial ask alike. The answer is for that
   edit and what it would remove; if that has changed since, the project asks again.
8. **A fit is a step like any other.** Undo puts back the values before it, Redo the accepted result. Neither fits. A
   scan's dataset fitted alone is then shown with that result again, not with its row of an earlier run. A start typed
   for the dataset after that fit stays shown over it, and the next fit begins from it. The correlations are held
   packed, each name once and a pair as its numbers: 1 MB instead of 26.5 MB for the largest example. A project's file
   keeps the start of its last fit, so an opened project has that one step. Its Undo brings back the values and
   uncertainties; Free boxes and relations stay as the file has them, because the file does not keep the earlier ones.
   The fit's results files (ADR-0026) follow Undo, Redo and a rejected trial: each fit keeps the texts of its two files
   for the session, and they are written back at once, as a fit writes them. Where no fit is held they are removed,
   but those of the fit in the saved project stay, or come back, until a Save stores the project without a fit. A scan's
   results stay.
9. **The assistant's trial stays apart** until it is accepted, or the user or an edit with no way back takes it over,
   and then joins the history in one go. Rejecting it brings back the project, the scan's run record and the redo steps
   as they were when it opened. A report the trial saved goes with it, its row and its file, unless either changed since.
   While the assistant works on a trial, edits, Undo and every save are refused (ADR-0055).
   **A fit shown step by step keeps its own steps out of the history.** The boxes it ticks, the relations it adds, the
   Undo it clicks and the edit that takes them back are none of the project's steps. The stacks, the revision and the
   redo steps are set aside when it starts, and no older step makes room for what it writes. A kept fit is one step
   from the revision it started at. One that is stopped or refused leaves the history as it found it, with the edits
   the user made meanwhile after it.
   **While it plays, Undo and Redo are off**: the buttons, the shortcuts and the calls alike, with a reason that names
   Stop, as they would take one of its steps and not the user's. The assistant's own Undo takes back one step, named
   when its pointer is pressed on the button, and only that press turns the button on. The user changes only what
   is there: a value, a Free flag, or a setting that no row, name or parameter depends on, such as a title, a cutoff, a
   dataset weight, a background point's position, a stop rule or a report option. That ends the fit and stays, once the
   project has taken it: a press or text still being typed ends nothing, and a step it got in the way of is played
   again. Every other edit waits for its end, so
   the relations are always the fit's own and it takes them back by their names. An edit waits unless its kind says it
   works in place (`Edit::in_place`), so a new kind waits until somebody admits it, and a harmless one may wait too.
   The project decides this where it takes an edit and shows why there, naming Stop. A control passes nothing on, and
   nothing shows it again. An action that adds, removes or replaces something asks before any work of its own, so the
   answer is the same between two stages and while one calculates. A route that leads there asks before its first step
   already, such as reading a file, listing a folder or opening a chooser or a question, and again when a question is
   answered that was open before the fit was shown (`ProjectViewModel::takesChanges`); a value that cannot change while one calculates is
   refused with that reason. The fit waits while any dialog or file chooser is open, for as long as the user leaves
   it, and goes on once it is closed (ADR-0057); for any other control its pointer waits five seconds at most, not
   counting that time. What the fit itself writes is
   told by who writes it, not by the kind of edit.
   The Undo and Redo keys on a control of the project are the user taking over (ADR-0057, "Real manual input between
   tools"): they undo and redo nothing but end the fit, which takes back what it wrote and leaves the user's steps as
   they were. No other key ends it.
   Until it has ended, Save, a recovery copy and a tutorial that would set the project aside all leave the project
   alone; so they do while a trial is open.
10. **Modified means not at the saved revision.** Undoing back to the saved state clears the mark. The number of a state
    is never given to another one.
11. **Bounds.** 20 steps or 200 MB on the desktop, and 20 steps or 50 MB in the browser, over both stacks. The oldest
    undo steps go first. Measured over the 77 example projects, a copy of the whole document without data takes at most
    2.5 MB and 3 ms, so on the desktop the count decides.
12. **A refused calculation takes its edit back.** The history is then as the edit found it, with its redo steps and
    any step the bounds took. A refused Redo goes back too, and its step stays to be redone. What the edit found is
    kept only until its calculation succeeds, within bounds of its own as large as those of point 11. Edits made while
    an earlier one still waits go back before it, newest first, and a load or a text says how it ended only then. An edit
    stays without a calculation only while the project lacks a structure, a link to one or the reflections of a
    time-of-flight single crystal, and nothing else is wrong.
13. **Results cleared for a fit are kept until it writes its own.** They are copied into the project's `analysis` folder
    in the same write that clears them. A fit that ends before it changed a result file puts them back, and so does the
    next opening when the app ended first. If that fails, the project cannot be changed or saved until it succeeds, and
    the message says where the copy is.
14. **An answer is for one change.** What the user agreed to about measured data serves the load of the chooser it was
    given for and no other. Closing that chooser forgets it.
15. **A file and the project change together.** A fit of one dataset of a scan writes the scan's run record. The new
    project is prepared first, then the record is written once, and what the folder then holds decides: with the new
    text the project follows, with the old one nothing has changed. The record is never written a second time to take
    the first back. While the folder shows neither, the project is held and the folder is tried again. A fit whose
    record cannot be written is not applied: its result waits, to be tried again or discarded. Undo, Redo and a rejected
    trial follow the same order.
16. **A missing line never zeroes a calibrated instrument term.** The line shifts and the X-ray terms may be left out
    of an experiment file and are then read as 0. When the instrument file record lists such a term, a file without
    its line takes the listed value instead, and the opening says so, naming the term and the instrument file. A zero
    for a listed term is always written, so it is read back as zero. A Text edit that deletes the line of a listed
    term is refused, naming it. A project saved by an older version with a listed term set to zero cannot be told
    from one that lost the line: it opens with the listed value and the message.
17. **Create experiment is one step with its files.** Its dialog only collects: the type, the instrument file, the
    values, the data and the answers about them. They describe an experiment that is not in the project. A file is read
    and checked when it is chosen, and a refusal is shown in the dialog. Until Create the project has no new experiment,
    curve, message, file or step, so Undo, Save, a recovery copy and a fit need no rule of their own, and Cancel only
    forgets the choices. Create makes the experiment on a copy of the project as it is then, with the instrument file
    and the values first and the data after them, and publishes the copy as one step. The data are read again for that.
    A file that changed since it was chosen, is gone, or gives a pattern the calculation refuses leaves the project
    without a step and without a copied folder, and the dialog open with every choice and the reason.
    A file refused as it was chosen stays named with its reason in place of the one before, and Create waits for another.
    The files of a folder that were left out are named in Messages with the experiment made, not before.
    Only an instrument file replaces a value the user typed: data and another type fill the values left as they were.
    The same holds for each further detector bank, whose values Load measured data asks for: an instrument file chosen
    later replaces the answers of the banks it is matched to, and the other banks keep theirs. The match is for the
    banks it was made with, so data with other banks ask for it again. A file taken out or replaced takes the values it
    filled with it. If reading again would ask what was not answered, Create stops and asks it. Create takes exactly the
    files that were chosen: one that came into a copied folder since stays out, and a linked folder holding one is
    refused, as a fit reads the whole folder. A Create pressed while an edit is still being calculated goes on by
    itself once that is done, and Cancel ends the wait. During a fit or another load Create is refused, and the dialog
    says why. When the project is closed, replaced or set aside, the choices are forgotten.

## Consequences

- Every edit can be undone without its page doing anything, and a forgotten footprint does not compile.
- A new saved item that no section lists would not come back on Undo. It is added where its category is declared in
  `core/src/history.cpp`.
- The command line's `undo` is another thing and stays as it is: it puts back the start values saved with the last fit.

## Alternatives considered

| Alternative | Why not |
| --- | --- |
| A copy of the whole project per step | Simple, but a step would hold the measured data and the fit record again |
| An inverse for every edit | 181 edits, so 181 inverses to keep right, and each would be a new place to forget something |
| Keeping loaded data in memory for Redo | Tens of megabytes per step in a browser that has few |
| Keeping replaced data on disk | A second store next to the project, to clean up and to explain |
| crysta's parameter commands | They cover parameter values only |

## Amends

- ADR-0003 and ADR-0005: the undo stack is the core's.
- ADR-0017 (app GUI design) §17 and the app bar: Undo takes back any edit, and Redo is enabled when there is a step.
- ADR-0024 decision 8: the record of a relation edit is a step of the history.
- ADR-0026: what happens to older steps when a scan's results are replaced or reset.
- ADR-0055: the assistant's trial.
- ADR-0069: a save adds no step.
- ADR-0126: loading over measured data asks first and cannot be undone.
- ADR-0129 (instrument resolution): a calibrated instrument term set to zero stays zero, and a missing line takes the
  value the instrument file record lists (point 16).
