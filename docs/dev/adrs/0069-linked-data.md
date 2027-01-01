# 0069. Linked measured data

- **Status:** Accepted
- **Date:** 2026-11-04
- **Implementation:** 🟡 Partially implemented — several files at once from file and web, a scan reading a linked
  folder, Copy data into the project, data not found with Locate folder…, the Data on save setting and the large-save
  question are in the app; a single experiment's linked data file and collection data stored by id and digest and
  fetched at fit start remain
- **Priority:** High

**Extended by [ADR-0130](0130-copy-or-link-online-data.md):** data from a web address, a collection scan of
several files and large files are linked by one source and one digest, read through one cache shared by the app, the
command line and Python.

**Extended by [ADR-0088](0088-series-of-joint-fits-and-linked-data.md):** a series of joint fits is copied or linked as
one folder, and the Save as dialog shows the per-save decision as its Measured data row.

## Context

Measured data entered a project only by copy: an experiment holds its data in its own `.edi`, and a scan read a
folder that had to sit inside the project. Users with hundreds of files, or with data in a shared folder, asked to
load several files at once and to keep large data where it is. crysta now lets a scan read a folder anywhere.

## Decision

1. Load measured data From files…, From a folder…, From EasyDiffraction database… and From web address… take several files.
   For more than one, "Load N datasets as" offers separate experiments, each a copy of the selected experiment's setup named after its file, or one experiment with a
   scan, the selected experiment its template. Up to five files default to separate experiments, more to a scan.
2. A scan's files are copied into `scans/<name>` in the saved project, or linked: the scan reads their own folder.
   Separate experiments hold their data, or link it: each reads its own file where it is (`_data_source.path`). Linked
   files from a data collection keep the entry and the file's digest instead (`_data_source.collection_id`,
   `_data_source.digest`): the app downloads the file when a fit starts (or on Download, shown where the chart would be), checks the digest, and keeps
   it in its cache, which serves the next opening. The rule is the same for every kind of data: a powder pattern
   and a single crystal's reflection file are copied or linked alike, a collection's file by entry and digest, and a
   scan's files are copied or linked as a folder. A scan of collection files is copied until a scan can name its
   files by entry and digest. A file of several datasets (a FullProf file's codes) is copied, one experiment each,
   since a link names a file and not one of its datasets. The choice is "Copy data into the project", on for up to 20 files and 50 MB,
   off above.
3. A linked folder is stored relative to the project when it can be and absolute otherwise; crysta re-expresses it
   when the project is saved elsewhere.
   A scan's result rows name the folder as a save writes it, so the scan goes on after the project is opened again.
   Rows that spell it otherwise (an absolute path) are read, and continued, while that path leads to the scan's folder;
   the same file names in another folder are not the scan's. When the rows name another folder than the scan's, the scan
   has no results: it is not fitted, no page, report or export shows the rows, and a fit in the app starts with the first
   file and replaces them. Until then the files stay, so Undo of the change shows them again (2026-12-26).
   Nor does the app show how the last run on that other folder ended. The folder is always judged from the project's own
   place, also when the results are read from a copy (Save all patterns), and a copy of a read-only project names the
   folder in its rows as it does in the project. If the folder in the rows cannot be followed, Save all patterns refuses.
   A save, a .zip or .h5 and such a copy write the folder in the rows as the project they write declares it, in every
   results file, the intensities of a Le Bail or Pawley scan included. Rows of another folder keep its name, and copied
   files never take that name.
   A .zip or .h5 counts as a project folder at its own path: `../data` in it is the folder beside it, so a link holds
   when the archive and its data move together. Writing an archive and opening one convert the links, and the folder an
   open archive works in has its own; a report written back into the archive converts its copy's links the same way.
   The rows of a scan's results name each measured file with its folder, so they are converted together with the link.
   Only link items on a line of their own are read, never a line inside a text field such as a description, and only a
   relative '/'-separated link moves: an absolute one, a drive path such as `D:run.xye` or a share stays as written.
   The archive marks this rule (a .zip's comment, an attribute of an HDF5 project's file collection) and records the
   SHA-256 of each linked file, a single file or an HDF5 series' file, in `_data_source.digest`. Data outside the
   archive is used only while that checksum proves it is the file that was linked; a scan's folder records no checksum
   per file, so it opens as not found until Locate confirms the folder. A recorded checksum is never replaced by a save
   or a report written back: a file that no longer matches it is written as not found, and a link marked so stays
   marked until Locate, which records the located file's checksum. A save into an archive records the checksums in
   the project too, so a later Save or report in the same session keeps them (the project's own text holds a checksum
   only for a collection's file, so the open project takes the checksums its save recorded and each archive write
   takes them from it), and a fit of an HDF5 series checks its
   file against the recorded checksum once when it starts: a file replaced since stops the fit with Data not found.
   After opening, such a file is read in one way only: as a read-only copy of the bytes its checksum proved, made
   once, under the file's own name, whatever name the system allows (a space or an accent). Every reader goes
   through it: each block of the series a fit reads, dataset views, reports, Use as
   template, Copy data into the project, Python's export_zip and the read at opening. The file's size,
   modification time and change time are kept from that check and compared at each later read; when any moved, it
   is hashed again, and a file that is no longer the recorded one is not found until Locate, a listed scan
   included. A fit reads every block from the one copy and checks the file before each block, so a file changed
   during a fit stops it with Data not found and the fit never reads two versions. Up to 26.20 an archive's links named places seen
   from a temporary folder and carry no mark: their links that leave the project are not followed. All of these open,
   say "Data not found", and Locate repairs them; data the archive holds is used as before. A link to a place where
   nothing is keeps its path, so the message names what is missing.
   An experiment can load a measurement in the App or receive an embedded powder pattern from Python.
   Writing measured intensities through Python changes a calculation grid into observations for Save.
   Editing a linked powder pattern's axis, intensities or uncertainties in Python embeds the edited observations
   on Save. Assigning a whole powder pattern does the same. The source file stays where it is.
   Set up an experiment from an instrument file before loading its observations (ADR-0129).
4. A project whose linked folder or file is missing still opens. The Experiment page shows "Data not found" with the
   folder and Locate folder…, or the selected experiment's file and Locate file…, which points it at the new place as
   one undoable change. The same change is made in the Sequential fit group (Analysis, Extra), where the data directory
   can be typed or chosen at any time, except in a browser, which has no folder to name; a typed path is absolute or
   relative to the project, and one that is no folder is refused at the field.
   The points of an HDF5 series are named after its file. The same file under another name keeps the names the project
   saved. Another file located in its place, such as a newer reduction, brings its own: the start dataset is then its
   point of the same number, the first when it has fewer, and the fits are cleared.
5. Data on save (Project page, Extras) says what a save does with a scan's linked files: include them, keep them
   linked, or ask on every save. Included files are copied into the saved project's `scans/<name>` and the written
   project reads them there; the open project points there only once the save succeeded, and a copy (Save a copy)
   leaves the open project as it was. The rows of the scan's results name the copies as well, so the scan stays fitted.
   Saving makes no Undo step: an earlier state names the copies too (ADR-0149).
   No Undo moves the project: one that brings back an earlier state leaves the folder, archive or browser place, the
   times and the names of the last save, and finds linked files from there. The choice is kept by the app for the project's folder, as the last
   selection is (ADR-0031), not in the project's files; until chosen it includes the data up to 20 files and 50 MB
   and keeps it linked above. Choosing to link when loading keeps linked data linked until the app closes the
   project, unless the project has a choice of its own, and only while that load stands: its Undo, or a calculation
   that refuses it, takes the choice back, and its Redo makes it again. Each save is an operation made at its start (Save, Save as to
   a new folder or a .zip, Save a copy, the browser's Save, Save as and Download): it carries this decision, the plan it
   was made from and the state it read (the model, its revision, and a receipt of every input file's content; a
   scan's files by their folder, number and size, unread, ADR-0026; the one HDF5 file that holds them all by its place,
   size, modification time and change time, all from one stat call and unread), and a save started meanwhile makes its
   own. An HDF5 file the save copies must still have that place, size and both times after the copy and until the
   project is published, else the save refuses. The change time catches a file put in its place with the same size and
   a copied modification time, since no program can set it on Linux and macOS, and Windows keeps one on NTFS. Where a
   file system keeps none (FAT, some network folders), only the place, size and modification time are compared. A file
   the project carries is linked into the save's stage, which itself moves its change time, so for it the size and
   modification time are compared. A plain scan's frames carried in the project are hashed when the save begins. The
   writer links a frame into the stage, so the stage holds the project's own file: the stage gets a copy of its own,
   which must have the hash the frame had when the save began, so a frame rewritten before that copy is refused and
   one rewritten after it is not published. A Save in the project's own folder makes no copy of a frame that only the
   folder and the stage hold: it is hashed there, and the old name goes with the old folder. A frame with a third
   name, or on Windows, is copied. The last look, at the old folder already moved aside for the swap, knows each
   carried frame by its state from one look-up, another size or write time refuses the save by name, unread.
   Another file with another change time, as a program leaves that writes a new file and renames it, is read and
   refused where its bytes are not those the stage's copy was checked against: a virus scanner or a cloud client moves a
   change time without touching the bytes. A copied frame is noted again after its copy, and from then on another change
   time alone has it read. What the system does not answer is no difference; Windows is asked by the long form of the
   path, and where it still opens nothing, the size and write time the folder lists are compared. What stays open: a
   change after this look, in the moment before the old folder is removed, is not seen; neither is a rewrite of a
   copied frame at the same size that also puts the write time back before the frame is noted again, nor, where a file
   system keeps no change time, one that puts it back later. A scan folder outside the project, a project not saved
   yet included, costs a save that leaves it linked the same however many files it holds: none is opened or looked at,
   and the save notices only that the folder leads elsewhere. What is in the files is no part of such a save; a series
   of joint fits names the points whose files changed since their fit. Once a Save as is published, a scan with
   extract rules reads the shown dataset's values again from the new place, so it opens that one file once. A save
   that may copy the frames in, one that asks included, notes each frame's place, size and both times when it begins
   and reads the frame once, as it copies it. Once read, the frame must still be as noted, so one rewritten since the
   save began is refused, and so is one the save did not note. The copy shows its progress in the status bar, with a
   Stop that leaves nothing written. A scan linked online is checked against the file list the project saved instead,
   as its files may still be downloading when the save begins.
   A save of a changed project is planned again, a copy or a download too, so it holds the project as it is when
   the user answers; bytes copied that differ from the receipt refuse the save. The
   assistant's save, unless it names untitled work, runs that second save once
   before it answers, so it reports what was saved. The app writes the assistant's work report into the project's
   folder itself: that write waits while a save holds the project, and a save waits for one already started, at most
   one second in all, its retry included; a write that takes longer is found as any other change is (ADR-0057).
   A save holds its project from before its plan until its publication and every notification of it are done.
   Meanwhile edits, Undo, the assistant's changes, a fit start, another save, and opening, creating or closing a
   project refuse, saying the project is being saved; a dataset chosen meanwhile is shown once
   the save is done. A question or a browser picker waiting on the user lets go of the project;
   the answer takes it again and checks the plan before anything is written. A change is committed
   before it is announced, so whatever reacts to an announcement reads the project as it now is.
   A save does not start while a fit runs or is still publishing its end.
   What a save carries is checked against the writer's own boundary, as crysta states it: every file it does
   not regenerate, the part of `project.edi` it keeps (also when the record is a link the save replaces), and each
   link, to a file or a folder, by the text it writes, with the bytes it reaches when it reaches a file.
   Every save is staged whole beside its destination, the project's own folder included, and checked in full. The
   check runs again right before the last writer. A folder is published by renaming the checked stage into place;
   no rename replaces anything, so a fresh destination that appeared meanwhile is refused, and the project's own folder is
   moved aside first and put back if the stage cannot take its name, or if another program added or changed a file in
   it since the plan: the save is then refused, as that file would go with the folder. A file that only the system
   writes (`edi::system_file`, such as `.DS_Store`) refuses no save. A .zip, a browser place or a download stores
   what a link to a file reaches: the stage's links are replaced by those bytes, checked against the receipt as
   they are written, before that writer reads it, and a link to a folder or to nothing is refused. Those three
   store the same members, by the stored-copy rule of ADR-0052, and the size question and the link check follow
   that rule, so nothing counted or checked is left out later and nothing left out is refused. The size question
   counts what the save writes, carried files included and, for those writers, what their links reach. Writing
   reports back into a project's .zip is an operation too: it holds the project, copies its folder into a stage
   checked against a receipt of every file, and writes the .zip from that stage.
   Fit and Download wait for the collection files of exactly the experiments that need them, each by its entry and
   digest, through every retry; a request is told it succeeded only once those experiments hold their data, and is
   refused when one of them leaves the project or names another entry. An experiment added, moved or
   removed meanwhile does not part the others from their data.
6. A save that would write more than 100 MB asks first, counting what it writes: its generated files; every file
   it carries over when it writes the whole project (another place, a .zip, a browser place), a regenerated file
   counted once; and the linked files when they are included. With linked data: "This save writes 1.2 GB
   (240 files). Keep the data linked instead?" with Keep linked, Copy anyway and Cancel; without, Save and Cancel.
   Save into the project's own folder asks only when it would copy linked data. An answer belongs to the question it
   answers: a later question, or another project opened meanwhile, makes it do nothing.

## Consequences

A project with linked data needs that data on the machine that opens it. Included in a save, a linked experiment's
data is written into its experiment file and a linked scan's files into `scans/<name>`.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Copy everything always | Rejected by the owner (2026-11-04): large scans make projects and saves slow |
| Absolute paths only | Rejected: a project moved together with its data would break |


## Copied datasets before the first save

The common copied-scan loader can keep its files in the project's existing temporary
data root, or a fresh archive working root if none exists, before the project has a saved
location. Its `path` and metadata path remain empty; `scan_data_root` supplies the already
supported source for scan reading and the delegated save's carried data. A failed import
removes a newly made working root. A successful one retains the files for Undo and Redo.
This also supports browser directory uploads: their memory-only source cannot remain an
external link after a reload. Saved desktop projects keep their existing linked default.
