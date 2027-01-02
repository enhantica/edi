# 0137. In-place project writes

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ crysta `output::replace_files`, `output::ProjectLock` and `output::recover_project_writes`
  (`crysta/project_output.hpp`), called by crysta's calc, folder save, load and results publication, edi's
  `replace_project_files`, `lock_project` and `recover_project_writes` (core), `edi._project_output` (Python) and the
  app's Save; archive saves in `core/src/project_archive.cpp`
- **Priority:** High
- **Forward constraint (binding on new features):** a command that replaces files of an existing project writes them
  as one set through `replace_files` (Python: `edi._project_output.write_project_files`), and any other writer of a
  project folder (a save, a publication, an append) holds the project's lock for its whole change. It never stages a
  file under a fixed name of its own, and never keeps a backup where another writer could reach it.

## Context

In-place calc writes the calculated series into each experiment document. Each fix for one failure brought the next:
files replaced one by one left a project with series from two runs when a later file was refused, and the rollback
that followed used fixed `.tmp` and `.old` names, so two runs on one project could publish each other's text or
remove each other's backup. Archive saves had the same shared draft name. The same design question kept coming back
in a new place, so it is decided once here. It extends [ADR-0039](0039-project-output.md), which owns how a single
file is written, and follows crysta's results publication, which already writes a set of files under one lock.

## Decision

1. **One writer at a time, one lock.** Every writer of a project folder holds the project's lock for its whole change,
   and every load holds it while it reads. The lock is a file outside the project, named by the folder's resolved
   path, in a folder of the user's own (`/tmp/crysta-locks-<uid>` on POSIX, the local application data on Windows),
   so it stays the same lock when a save swaps a new folder in at that path. A thread that holds it takes it again at
   once, so a writer inside another (a save writing its report settings) does not wait on itself. Nothing is written
   into the project to hold it. The writers, each under this lock:
   - a write set (`replace_files`, `replace_file`, `copy_into`), an append (`append_file`) and a removal
     (`remove_file`), so scan rows and notes too;
   - crysta's results publication (`PublicationWriteLock`, `publish_result_files`, a scan clearing its results,
     record retirement), whose readers (`PublicationReadLock`) hold the same lock, and whose record stages in a
     folder of its own name;
   - a folder save and save as (crysta `save_project`), from before it copies the source to after the new folder is
     in place, holding the lock of the destination and of the source in one order, the source's even when it is
     missing for a moment;
   - the app's folder Save, from its stage to its swap, and every swap of a staged folder into place.
2. **Private to the run.** The new texts, and the files they replace, live in a run folder of this writer's own
   (`.crysta-write-<random>`) inside the project, so they are on the same disk as their destinations and no other
   run can reach them.
3. **All or nothing.** A journal in the run folder says the set is `prepared` while files move and `committed` once
   every file is in place. A refusal puts every file back, carrying on past a step that fails, and the message names
   any file it could not put back and the run folder that keeps its earlier contents. A link the set made a folder
   of its own is put back as a link: the journal records each link the set may replace, and an append or removal
   that replaces one writes a journal of its own first. Journal paths are relative to the project, so a record that
   reached another folder can never touch this one. The next writer or load, holding the lock, settles a run folder
   a crash left: before the commit every file goes back and every link is a link again, after it the folder only
   goes. Anything it cannot put back, or a record it cannot read, keeps the run folder and refuses, so nothing reads
   or writes over half a write.
4. **What it saves is what it calculated.** Calc reads the project's documents before it loads the project and
   builds each new text from those bytes; another file that changes during the load refuses the run. When it
   writes, the set compares each document with the bytes it was built from (`based_on`). A document that changed
   is replaced only if its new text, made again from what the document holds now (`rebase`), is the same: the
   change was all in the calculated series this calc rewrites, as when two calcs overlap. Any other change refuses,
   so one run's results never land on a document another writer has edited. A fresh `--output` copy compares the
   source as both of its reads saw it, following linked folders. A writer's run folder is never counted as a change.
   At publication, under the lock and before anything moves, calc checks again that every other file of the project
   is still as it first saw it, so no series is published for a different or older authored input; a change refuses
   and the user runs calc again.
   Measured data linked from a collection or a web address (ADR-0130) arrive with the calculation, after calc chose
   its documents. So calc asks an experiment's type, not its data, whether it has a series to write: every experiment
   but a single crystal has one. The series goes into the project's own experiment document, never into the linked
   file or its copy in the cache, and with `--output` only into the copy. A linked scan that names no template file is
   calculated on its first file's points, and the project goes on naming none. Linked data that cannot be reached, or
   do not match their link, refuse the run before anything is written.
5. **A set may take files away.** `change_files` replaces some files and removes others in one journalled set.
   The app's scan Reset fits removes the result files and writes their copies into a set-aside folder in one set,
   and its Undo writes the wanted files and removes the others and those copies in one set, so a stop leaves the
   results before or after, never a mix; the run record's swap and its restore are sets too. A folder of set-aside
   results is named `results-…` while they may come back. Once the project has results of its own beside them it is
   renamed to `kept-…`: edi then never puts them back and never deletes them in that project. What versions up to 26.20
   set aside for an Undo and left behind (`taken-`, `replaced-`) goes when the project opens with results of its own in
   as many rows; otherwise, or when a folder is a link or holds any other file, it stays and the app says where it is.
   A copy of the project elsewhere (Save as, Save a copy) leaves the set-aside folder out, also when a link or a file
   stands in its place; a Save in place keeps it. So does a Save as of a project that works in a temporary folder (opened
   from a `.zip`, or not saved yet), as that folder goes with the save. A `.zip` stores no set-aside results: the app says that they are gone when the
   project is closed, and where they are until then. A results
   publication journal that is there but cannot be read refuses the load or archive, as a missing one does not.
6. **One file is a set of one.** `replace_file` writes through the same set, so every writer of project files takes
   the lock and uses private names.
7. **Saves carry no writer's record.** A save settles what a stopped writer left in the source before it copies it,
   and leaves out of the new tree any write set's run folder, publication journal or record staging folder, so a
   record never reaches a project it was not written in. Load, Save As and reopen all settle first, so none of them
   reads an unfinished write.
8. **A folder swap keeps the earlier project under a journal.** A save that puts a whole new folder at a project's
   path (crysta `save_project`, the app's Save into the project's own folder) builds it in a holder of its own beside the
   project (`.<name>.crysta-save-<random>`) whose journal names the project and says `staging`, then `swapping`.
   The swap moves the earlier folder into the holder and the new one to the path; until the new one is in place
   the earlier one stays in the holder. The next lock holder (a load, a save, a calc) settles holders first, the
   path empty included: when the journal says `swapping` and the path is empty, the earlier folder goes back; when
   the new folder is in place, or nothing was swapped, the holder goes. A holder is removed only when its journal
   names this project, never by its name alone, and one it cannot settle is kept and named. Every command looks
   at a project folder, whether it exists included, only under its lock, after settling: every Save and
   Create over a folder settles its destination before it decides the destination is free. Save project as, Save a
   copy, Create and command `--output` write to a new name and settle nothing there: a name beside which a holder keeps
   a project is refused (`stopped_save_beside`), so a retry never places a second project beside a kept one. A caller that places the new folder itself (Create
   over a folder) moves the earlier one aside under the same journal in an `aside` state; a stop with nothing at
   the path puts it back, and a stop with a folder there keeps both and names them. Python follows the same rule:
   `Project.save_as` (a folder, a .zip or an .h5) and `export_zip` write only to a name nothing holds, checked again under
   the name's lock and published with the rename that refuses an existing name; any existing entry, an empty folder or
   the project's own earlier place included, is refused with words that point to `save()`, which keeps writing the open
   project to its own place. There is no flag to replace.
   A project whose folder is opened through a link has the real folder as its place from then on. A link above it stays
   as given. When it leads elsewhere since, every save is refused, one to a new place too, until the link is put back.
   A project without a folder of its own is never checked. A save never follows a link at its destination, and refuses
   one that leads to a folder with anything in it.
9. **Archives.** An archive save writes its draft in a folder of its own beside the archive and renames it into
   place; only the last rename differs between replacing an archive and making a new one. The draft is flushed to the
   disk before the rename, since a disk may keep the new name before the bytes and a power cut then leaves an empty
   file. A disk that refuses the flush refuses the save, and the earlier archive stays. The folder is flushed after the
   rename; a drive that cannot do that has a whole archive all the same.
   The draft folder has a marked lock file beside it, as the folders opened archives are worked on in. A later save in
   the same folder removes what a stopped one left under their rule: edi's mark, the lock free, nothing written for 30
   days. Until then it stays, since it can hold the only copy of that save's edits.
10. **Permissions.** A project folder a save makes at a new name takes the permissions and the group of the project it
    was copied from, no more open than the user's umask allows, and its owner may write, so a private project stays
    private. In a folder that hands its own group on, that group stands. A project that had no folder of its own, or
    was opened from an archive, gets the usual permissions; one the app works on as a temporary copy, because its folder
    may not be written, takes that folder's. A folder that replaces one keeps that one's; crysta's writer does this for
    every save. A .zip or .h5 file at a new name takes the same from the project's folder, without the right to run it,
    or from the archive the project was opened from; one that is written again keeps its own permissions and group.
    The new folder of a command's `--output`, of an export for another program and of a scan's saved patterns takes the
    permissions of the project's own folder too. A single file written to a place the user names (a report, a pattern, a
    picture, an instrument file) gets the usual ones; an instrument file that replaces one keeps
    that one's, and is on the disk before it takes its place.

    A project with a `structures`, `experiments`, `analysis` or `reports` folder that this user may not write into is not
    saved to its own place, from the app or a command: the save names the folder and asks for a new place.

10. **A save never goes over another program's changes unasked** (owner, 2026-12-24). A load notes the SHA-256 of each
    file a save writes new: `project.edi`, the structure and experiment files, `analysis/analysis.edi` and
    `reports/report.edi`; of an archive, the one file. A save to that place compares them under the lock, and one that
    changed or was added stops it, with the files named and nothing written. A file that is gone does not: nothing is
    lost, and the save writes it again.
    - *By content*: a file only touched, copied back as it was, or with its line ends turned by a checkout is no change,
      and a drive that keeps whole seconds or gives coarse times hides none.
    - *edi's own writes are not another program's*: each of its saves, and a report saved alone, takes the note anew. A fit's
      and a scan's results, exported patterns and the user's other files are not compared, as a save carries what is on
      the disk; the recovery copy and *Save a copy* are other places and change no note. An Undo brings back values, never
      an older note.
    - *An archive keeps its own note*: a project opened from a `.zip` or `.h5` works in a folder of edi's own. A save
      into that folder, as a fit's before the file is written again, notes the folder and leaves the archive's note
      as it was, so the archive is still compared when it is written.
    - *The app asks*: Save as…, Overwrite or Cancel. Overwrite is for the files as they were when it asked: a later change
      asks again. The assistant's save is refused with the same words, as only the user answers (ADR-0057). Saving over
      them is no step of the history, so Undo does not bring the other program's files back.
    - *Python and the commands refuse*: `edi.IoError` names the files; `project.save(overwrite=True)`, and `--overwrite` of
      `fit` and `undo`, save all the same. The in-place `calc` keeps point 4. A `fit` refused at its save keeps the
      fitted project in a new folder beside the project, `<name>-fitted`, and names it, so a finished fit is kept as far as
      the disk can be written. Where that save fails too, the folder goes only if it is empty; else the refusal names it.
    - The web app compares the files of a place on the disk as it writes them (ADR-0052 decision 9) and refuses.

11. **What a save does not keep is said when the project opens.** The structure, experiment, analysis and report files are
    written new, so their comments and the items edi does not read go with the next save: those of an unknown category, and a misspelt
    or unknown item of a known one, whose setting then has no effect. Opening warns, naming the file, the items and their
    lines. Results that an earlier version wrote are not named, as a save works them out again. `project.edi` keeps both. What
    edi knows is asked of crysta's dictionary, for all files alike. So an item that stands in the wrong file is not
    named, nor is a misspelt one under `_edi_…`, `_iso_…` or the older `_peak`, nor an `id` of a table that has none.

## Consequences

- An editor or a synchronizing folder that writes a file while the project is open makes the next save ask, also when the
  user made that change on purpose. Opening the project again takes it over.
- A save reads the project's text files, or the archive, once more to compare them.
- Two calcs on one project run one after the other instead of mixing. A command waits while another holds the lock.
- A crash leaves a run folder that the next write of the project settles. Until then the project may hold the new
  files of a set that had committed, or the old ones of one that had not, never a mix.
- A link the set turned into a folder of its own is a link again after a crash before the commit.
- A load waits while a writer holds the lock, and readers of results no longer read side by side; both are short.
- A project with a write that cannot be settled does not open until the kept run folder is dealt with; the message
  names it.
