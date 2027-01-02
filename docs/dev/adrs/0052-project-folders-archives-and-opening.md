# 0052. Project folders, archives and opening

- **Status:** Accepted
- **Date:** 2026-10-25
- **Implementation:** 🟡 Partially implemented — folders, archives, export, the open routes and the save sequence on
  the desktop app, the command line and Python, and the web app's places (decision 9); the web app's checks in a real
  browser are pending.
- **Priority:** High
- **Forward constraint (binding on new features):** a project is one folder; every surface reads and writes a project
  archive through the core's `project_archive` functions and saves through `adopt_saved_project` after the write, so
  no surface gets a second archive format or a save the others cannot reopen identically.

## Context

A project made in one app should open in another (owner, 2026-10-10): the desktop app, the web app, the command line
and Python each need to open a project from its folder, its `project.edi` or a `.zip`, and to hand it on as one file.
The web app had its own archive code on Qt's private zip classes, which the core cannot use (ADR-0009: the core is
Qt-free). A save rounds what it writes, so the open project must take the written values and the
calculated pattern must be recalculated from them, or the file and the screen disagree (owner, 2026-10-18 and
2026-10-24). Opening taurine took 2.5 s, 9.4 s the second time; nearly all of it was the pages being rebuilt and drawn,
not the project being read (measured with the app's software renderer, as on the test machines).

## Decision

1. **One folder.** A project is its folder (`project.edi`, `structures/`, `experiments/`, `analysis/`, `reports/`) on
   every surface.

1. **The archive.** A project archive is a `.zip` of the folder with each member named relative to it, deflated and
   carrying its file's time. Build and cache files are left out: hidden names, `build` and `__pycache__`
   folders, `*.pyc` and a save's `*.edi-staged` files. A name that starts with `.` is hidden, unless a digit follows:
   there the dot is a decimal point, and `.5K.dat` is a measured file. A member is named by where it is in the folder: a link to a
   file is archived as that file under the link's name, and a link to a folder or to nothing refuses the archive. The
   core writes it (`project_archive_bytes`,
   `write_project_archive`) with miniz, compiled into the core. Reading accepts `project.edi` at the archive's top or
   inside its one top folder, so archives zipped by hand open too. Every member name is checked before anything is
   written: an absolute name, a drive, a backslash or a `..` component refuses the whole archive; a link is not
   unpacked. A member with a hidden name in any part of its path is not unpacked either, since no archive holds one by
   the rule above, and the opened project's warnings name what was left out. Files macOS and Windows add by themselves
   (`.DS_Store`, `._*`, `__MACOSX`, `desktop.ini`, `Thumbs.db` and the like) are left out without a warning.

1. **Opening.** `load_project` takes a folder, a `project.edi` (its folder) or a `.zip`. An archive unpacks into a new
   temporary folder. The archive is then the project's location (owner, 2026-10-25, reversing "an opened archive is
   never overwritten"): the project works in the unpacked folder and Save rewrites the archive from it, as for a
   project saved as a zip. In Python `Project.location` is the `.zip`, `save()` rewrites it and `save_as(folder)` moves
   the project to that folder, leaving the archive as it was. The command line is the exception: its `fit` and `calc`
   take a `.zip` too but write back only into `--output DIR`, since an input is never a command's output. Save opens Save project as only where writing back is
   impossible: a bundled example, an archive in a read-only place, or the browser's uploaded copy. The unpacked
   folder's other files, its reports among them, are carried into every save. An archive with a top folder can hold
   files beside it, which are not the project's: opening it warns, naming them (not a system's own, such as
   `.DS_Store`), and *Save* and `save()` stop before they rewrite that archive, as they would remove them. The desktop
   app asks, with Save as…, Overwrite and Cancel, and `save(overwrite=True)` rewrites it (owner, 2026-12-24); the web
   app refuses, and Save as keeps the archive as it is. The web app refuses this after a reload too, and when
   Save project as picks that same file: the browser empties a picked file at once, so its bytes are read before and
   put back. The same question comes when another program changed the
   project's files or its archive since the project was opened or last saved (ADR-0137 decision 10). There is one *Open project…*, the same on the
   desktop and in every browser (owner, 2026-10-25): a small dialog asks for a Folder or a Zip archive, then the
   matching chooser opens, a folder chooser for the project folder or a file chooser for a `.zip` (a chooser picks
   files or a folder, never both). No platform picks a `project.edi` file. A folder, a `project.edi` or a `.zip`
   dropped on the desktop window opens too. In this dialog and in Save project as, a choice the platform cannot do is
   disabled whole, its circle and its text, with no hover or press feedback, and its tooltip says why.

1. **Files edited in another program** open as edi would have written them, or are refused with the file, the item and
   its line. In `project.edi` a value can stand in single or double quotes and a comment can follow it; a save writes
   the item new, so opening names the comment. A byte-order mark before the first item of `project.edi` would hide that
   item from the save as well, so it is refused. The start values of the last fit name no structure when the project had
   one only (`structure.cell.length_a`). After a structure file is added, removed or replaced they belong to the structure
   that the fit's list of parameters or its correlations name. When that one is gone they are left out, and opening says
   that the last fit's results are outdated. Only where the record names no structure at all do they go to the one
   structure that has them all. A structure renamed in another program counts as gone. The
   same holds for an atom, an experiment, a phase, and an item that its atom or experiment no longer has. The
   record names only what was fitted, not what followed or was fixed again, so an owner it does not name counts as gone
   where the item is one of edi's. A misspelt name of a point or an atom looks the same, so the opening names each such
   row that it leaves out. Any other row is a typing error and refused, and in the text of `analysis.edi` on the Text
   tab so is every row that the record does not explain. Aliases and constraints are
   settings, not results: one that names a missing parameter is refused, and the message says what to delete.

1. **Where the project is.** The Project page's Location is the project's folder or `.zip`, never an internal
   temporary path. A project with none of its own yet says what it came from: *Not saved yet: example \<title>*, *Not
   saved yet: opened from \<name>.zip* for an archive in a read-only place, *Not saved yet: a copy of \<folder>* for a
   read-only folder. The web app shows *In this browser only*, or the disk's folder or `.zip` by its name (decision 9).

1. **Unsaved changes and temporary folders.** Opening, creating or closing a project, or quitting, while the project
   has unsaved changes first asks to save or discard them (a project with nowhere to write yet opens Save as). When a
   conversation chosen in Sessions would close a project that is not empty, the same question asks even with nothing
   unsaved. A new project the user asked the assistant for needs no answer: the open project is saved and closed, and the
   chat names it (ADR-0057). Each
   temporary folder (an unpacked archive, a zip-saved project's working folder, a copy on its way into an archive)
   carries its process's id. The app releases a project's folder when the project is replaced, saved elsewhere or
   closed, and a process removes the rest of its own when it ends. A project whose own place is in a temporary folder,
   the system's included, is never listed in Recent projects nor remembered as the last open one (the owner,
   2026-11-16): its folder can be gone at the next start.

   The folder an open archive's project is worked on in is in the user's own state folder,
   `EasyDiffraction/EasyDiffraction/projects` under `XDG_STATE_HOME` (`~/.local/state`), `~/Library/Application Support`
   or `%LOCALAPPDATA%`; `EDI_WORK_DIR` names another place, which should be private to the user. The system's temporary
   folder is cleaned after some days, even of files an open project needs, and a cache at any time. A save is staged in
   the temporary folder and moved there once the archive is written, so a full or read-only home stops no save: the
   project then works on in the temporary folder, as it does in the browser, whose files are in memory.

   Each computer has a folder of its own there, as a home folder can be shared, and no other computer cleans it. A
   process holds a lock beside each folder it uses, there and in the temporary folder; the lock file names the folder as
   edi's. What a crash left is removed once no process holds its lock and nothing in it was written for 30 days, since it
   can hold the only copy of a scan's results (`remove_stale_archive_directories`, at the first use in each process).

   A measured file can still go missing from the folder. *Save* and `save()` then refuse, naming it, since they would
   remove it from the archive. A save under a new name goes through with what is there and names the missing files
   before it writes. The same holds for a scan's results that are gone, until a Reset or a run that writes a new set of
   results; a Continue or a stopped run does not make up for them. A scan is not fitted until its measured files are
   back. A file the project does not read stops no save.

1. **Save as, and export.** The desktop app has one *Save project as…* (owner, 2026-10-25). A small dialog first asks
   for the format, a folder or a zip archive, and whether to save a copy, keeping the project where it is (the check box
   *Stay in this project*, hint "save a copy", since 2026-12-19; *Save a copy* before and in this text); then the
   system's dialog asks where (the button is *Save*). A project saved as a zip keeps
   the archive as its location: it works in a folder of its own and every later Save rewrites the archive from it. A
   copy is the project as it stands, written there, its values and location unchanged.

   *Save project as* and *Save a copy* replace a `.zip` or `.h5` file in the desktop app only when a person confirmed that
   file (the owner, 2026-12-29). The replaced file is never destroyed: it goes to the system's trash. Before the exchange
   it gets a second name beside it, as "run (replaced 2026-12-29 22.40).zip", or a copy of that name where the disk has no
   second names; without one nothing is replaced. Where there is no trash, on some network drives, it stays under that
   name and edi says so. It stays also when the exchange fails, as a network drive can report a failure after it was
   done; the message says that edi could not check the new file, and names the earlier one. A power cut in the moment of
   the exchange is not covered on every drive. A Save into the project's own archive keeps no earlier file, except one
   that another program put there and a person let the save replace: that one goes to the trash too.

   A look at the content is a help against a slip, not a promise about what is in the file: a `.zip` or `.h5` is taken when
   its list of members has `project.edi` at the top, or in its one top folder with no file beside that. Any other file,
   raw measured data for example, is refused: "This file is not an edi project. Choose a new name." A damaged `.h5` may
   have been one, so it is refused as a file that could not be checked. The project's own place is looked at the same way. A project that the open one links its data from is refused too, also when *Create*
   would replace its folder.

   The system's dialog asks. When edi adds the ending to the name typed there and that names a file, edi asks itself, with
   *Create*'s question. edi remembers the file as it is when the system's dialog answers, before its own question, and
   replaces only that one: a file that changed since, is gone, became a link, lies in another folder now or may have a
   stopped save beside it is kept and the save refused, and a name that was free then must still be free. A change between
   the person's click in the system's dialog and its answer is not seen, nor is one between the last check and the
   rename. The new archive is written whole beside the file and takes its name in one step, as a Save does; a failure or
   a stop keeps the earlier file.

   A project open in another edi has no lasting lock: that edi asks at its next Save. One *Save project as* is asked at a
   time: the next one, a Cancel or another project ends it, and a late answer to its dialogs does nothing. Choosing the
   project's own place is a *Save*, with its question about files changed elsewhere; a copy there is refused.

   Everything else needs a name that does not exist yet (2026-12-17), and so does every save without the system's
   dialog: Save report, a tutorial or the assistant. A folder, an empty one too, a link and a file with another ending are
   refused: "This folder already exists. Choose a new name." Nothing in it is opened, repaired or removed. A name
   beside which a stopped save keeps its project is refused too: opening that project, from Recent for example, gets it
   back, and the save only looks (the command line's `--output` the same). The reason:
   the system's question before a save does not say that a whole folder goes, and measured data or notes in it would
   be lost. The last check and the write are one step, a rename that refuses an existing name. Where the file system
   has no such rename (NFS, some network drives), an archive gets the name as a second link, which refuses any existing
   name. Where the drive has no hard links either (USB sticks in exFAT or FAT32 and SMB shares on macOS), the archive is
   copied into a file made new under that name, which refuses an existing one too. Only the rename and the link give the
   name in one step; the copy checks that the name still is its file before it says success. One that stops part way
   stays, since the name may be another program's by then, and the save asks for another name.
   On both kinds of drive a new folder is refused in plain words that suggest a .zip or .h5 file there or a folder on
   this computer: no other way to add a folder there is sure not to replace one another program made at that moment.
   *Create* keeps its own Replace question (owner, 2026-11-04). The web app's places still follow their own rule; it changes separately.

   `edi export <project> -o <file>.zip` and `Project.export_zip(path)` write the project's folder as last saved, as one archive; a project
   opened from an archive exports the unpacked folder, one with no folder yet a temporary save of it.

1. **The save sequence.** Every surface writes through crysta's writer (`save_project`), then calls
   `adopt_saved_project`: the open project takes the values a reopen reads, and, when they changed and the project held
   a calculation, it is calculated from them and written again. The file, the open project and a reopened project then
   agree, the calculated pattern and R factors included. In the app this is not an edit: the project stays unmodified
   with nothing to undo. A project still being built (no structure yet, or an experiment without data) is read back the
   same way: the loader's rules for a whole project are lifted for the readback, so its written values are adopted
   too. A calculation can give an infinite value (a peak width of 1e20, say), which no number in a
   file spells, either in the calculated columns or in the residual derived from them. Such an experiment is not a
   result, by crysta's one test: it is written uncomputed, it has no R factors, and every calculation, the save's own
   and any later one, leaves it calculated with no values, so no view shows them. A NaN is a point that was not
   calculated, as before. While the assistant works on a trial, edits, Undo and every save are refused (ADR-0055).

1. **Opening fast.** The pages let go of a project before it is replaced and are built again in the background, one
   after another in the order Project, Structure, Experiment, Analysis, Report (owner, 2026-10-25): asynchronous loaders
   that the app's own incubation controller builds in slices of about 50 ms per turn of the event loop, so input and
   drawing go on between slices. On taurine every tab is enabled about 3.2 to 3.5 s after a first open and 3.8 to 4.1 s
   after a second, against 8.6 to 9.5 s with Qt's own controller; 12 ms slices took about half as long again. Each app-bar tab stays disabled until its page is built, with the tooltip *Preparing
   this page…*; while pages build, the status bar shows *Opening project… N of M pages* with a progress bar in the fit
   area's place, gone once every page is built. A page past Project that was shown when another project opened gives
   way to the Project page. Once made, the Project page is the one that stays when another project replaces the open one
   (2026-11-25): a press on it and its open Load menu went with a page let go, so in the browser a click in the first
   seconds after opening a project was lost. The replaced project's preview stops
   first; then the page lets go of it, before the next is published and the old one destroyed: its description, Extra
   and Text are empty until the next is there, a description field in use gives up the focus, and the Save as menu, the
   Create project and Replace dialogs and the export's folder dialog close. A project the assistant makes itself is put
   in place in one step, without this: the description then shows the next project directly, and the Create form is
   already closing. With the next project the page shows no create under way and an empty Create form, whose folder for new
   projects is remembered; it shows Main as the user left it, the groups open, the row and the scroll (the owner,
   2026-12-11, replacing a Main scrolled to its top with the Project group open). The Load menu and the window's own dialogs are left as they are. Opening another project meanwhile drops the
   pages being built, and the replaced project's
   worker is gone with it, so nothing of the first reaches the second. Quitting stops the pages being built and starts
   none: closing the window during a tutorial brings the user's project back just before the quit, and its pages were
   still building when the QML engine went. A Save while pages or the first calculation are pending runs the save
   sequence of decision 7 on the model, unaffected.
   Without a project, Project and Structure are built while Home is shown, 0.3 s after the intro (2026-12-29), in
   slices of about 8 ms with pauses as long, so Home stays even and both are there at the first click. Opening
   Structure by its tab or by Continue starts the untitled project once the page has slid into place and is not being
   built; a finished page stays, since there was no project to let go. Any other project still gets a page built afresh: the
   one built ahead is taken out of the window at once, and deleted once the opened project is drawn, since that takes
   0.15 to 0.2 s. No page is built before that, for at most 1 s in a window that draws nothing.
   While the pages slide to a finished one, no slice is built, for at most 2 s; a page opened before it is there goes on
   in slices of 4 ms, so it slides in evenly too and is there as soon as before.
   The Project page is the first one seen, so it waits only for what it shows: the sidebar's closed tabs and the rows of
   the closed Examples group are built once the last page is there, so they hold no page back: the tabs in the short
   slices of pages built ahead, the rows in view in one step. A tab or group opened earlier is built at once, so neither
   is ever shown empty.

1. **The web app** (owner, 2026-10-25). Every project there has a place, and Save writes into it: no download and no
   dialog. The place is the browser's own storage (its origin private file system, which survives a reload), shown as
   *In this browser only*: an example, a new project and, in Firefox and Safari, a project opened from the disk (a
   folder or a `.zip` uploaded) are worked on there. The first Save of a project into it in a session shows a dialog
   with the warning icon, *Saved in this browser only. The browser may clear what it keeps; use Save project as… to
   keep a copy on your disk.*, with Save project as… and OK; later saves show a short notice. A browser may clear what
   it stores (its site data, or Safari's removal of sites unused for about a week). At start the app writes one small
   file to learn whether the browser keeps anything for it: where it does not (a private window may not; Safari
   answers *UnknownError*), Location reads that the project is only in this tab, Save saves nothing and says so in the
   same dialog, and nothing touches that storage again; a write that fails later does the same, in plain words. In
   Chrome and Edge, where the File System Access API exists, Open takes a folder or a `.zip` on the disk, which stays the project's place: Save writes it back, the files a save removed from the folder are removed
   there too, but never what a stored copy leaves out (a `.git`, a `build` folder), and an archive is rewritten whole. A picked
   folder without a `project.edi` whose one visible folder holds one opens that project: its place is that inner folder,
   and the files beside it are read, as the project may link them, but never written or removed. Any other folder is
   refused, and the message says which to choose. Save project as… always opens edi's own dialog. In Chrome and Edge it
   is the desktop's: a folder or a `.zip` the user picks becomes the place (or, with *Save a copy*, only receives
   one), the chooser starting where the project is and suggesting its name. The browser empties a file the moment it is
   picked, so for a `.zip` or `.h5` the chooser opens last: once a running calculation has ended, the save's questions
   are answered and its files are ready. The browser's folder picker names no
   new folder, so the folder picked is always the parent, as in the desktop's Create and Save as: the project folder,
   named as the suggestion, is made inside it by the save itself, after the save's own checks. A name already taken
   there is refused, a project folder included. The browser cannot make a folder only if it is new, so saves that make
   one take turns across tabs (the Web Lock `edi-new-folder`, held until the place is recorded), a folder that holds
   anything right after it was made came from elsewhere and is refused, and a save into a new folder never writes over
   a file it finds there. A save that fails after making its folder, also when only its record in the browser fails,
   removes nothing: the browser cannot tell whose files the folder holds, and they may be the only copy of the work. The
   message names the folder that was left and asks to check it or to save under another name. The folder of a save cut
   short by a closed tab stays too, so its name is taken until the user moves or removes it. A Save into a
   place already on the disk first compares each file it would write or remove, or the archive, with what this tab last
   read or wrote there, by SHA-256 (kept changes carry it in their browser record over a reload). If another tab or
   program changed, removed or added one, the Save is refused, the disk keeps its version, and
   the message offers Save project as or opening the project again. Only a file the project surely never reads does not
   refuse it: one that is no `.edi`, lies outside `structures`, `experiments`, `analysis` and the scan folder, and is
   named by no project text. A file a stored copy leaves out (a hidden file, one in a `build` folder) counts as read only
   in the scan folder or where a project text gives its whole path; the Save then compares it and leaves it in place. An added one stays. One the Save would
   merely put back as it was read stays as the disk has it, and a notice names it. Create project's Location is such a folder too, chosen with *Choose…* and shown by its name; it belongs to that showing of
   the dialog and is forgotten when the dialog closes. Any step on a folder the browser cannot use yet, a cloud folder
   (OneDrive) still syncing, can answer *NotFoundError*, *NotReadableError* or *InvalidStateError*: the save is refused
   with a message that says so and asks to wait or choose another folder. In Firefox and Safari, Folder is shown
   disabled with a tooltip saying why, Zip archive is chosen and Save a copy is checked and disabled: OK hands a copy
   of the project, as a Save writes it, to the browser as a `.zip` named as the project came, leaving the project and
   the browser's storage as they are. The browser decides where downloads go, so replacing the original file goes
   through its own save dialog, which the notice says only for a project opened from a file. Open asks first for a
   folder or a `.zip`, then the browser's own chooser. Each place has a record in the browser's IndexedDB (kind, name,
   and the disk's handle), which Recent projects lists; a project's unsaved state is kept beside it three seconds
   after its last edit, so after a reload or a closed tab Recent projects offers *Continue where you left off* with
   those changes, until a Save or a discard drops them. Removing a row asks first when the browser deletes something
   with it, a project stored there or the unsaved changes kept for one; a row that only names a place on the disk goes
   at once. The page writes the browser's storage from a worker with
   synchronous file handles, which Firefox and Safari have where they lack writable streams.

   A tutorial records the browser-selected name and a SHA-256 fingerprint of the ordered project member names and
   contents after a successful Save As. The receipt belongs to the writing project generation and the card visit that
   requested the save. The authored menu card may hand the receipt to its following naming card. A download uses the
   lesson's offered ZIP name. The browser manages the final file name and location.
   The tutorial's Open chooser checks ownership for the requesting visit or the paired file-chooser card. Before
   replacing the working project it compares the chosen name and fingerprint with the saved snapshot. A learner-supplied
   starting project has no prior snapshot, so the chooser checks its name and that it can read its project members.
   A folder and its ZIP use the same member fingerprint. The desktop uses its canonical saved location.

   Amended 2026-11-27: one tab at a time runs the app (owner, 2026-11-25). Before the page loads the app it asks for
   the browser's Web Lock `edi-owner` without waiting. The tab that gets it keeps it until the tab is closed, crashes
   or is discarded, and runs the app. Another tab of the same site loads nothing of the app, so it reads and writes
   none of the stored projects, and says *EasyDiffraction is open in another tab. Close it there, then press Try
   again.* with a Try again button that asks once more. No tab takes over from another, and the tabs send each other
   nothing. A page that reloads itself to turn on isolation asks only after that reload. A browser without Web Locks
   starts the app as before, and a tab of an earlier version that is still open holds no lock until it is reloaded.
   No other tab can then discard a project's unsaved changes while this one saves them, so those changes carry no
   mark of a discard. The per-place locks and ADR-0100's first-save claims stay as they were.

   With a screen reader on, Qt lays an accessible element over each item, those of the pages beside the shown one
   included, and focuses it from script. The browser then scrolled Qt's window, 1600 pixels in one measured case, and
   the drawn app with it. The page therefore clips Qt's windows (`overflow: clip` in Qt's shadow root), whether
   accessibility is on or off: they cannot be scrolled, and the app's own scrolling is drawn, not the browser's
   (2026-11-25). Chrome and Edge know it from 90, Firefox from 81 and Safari from 16; an older one keeps Qt's
   `overflow: hidden`. The rule is added once, to the screen Qt makes at its start. A screen Qt made later on the same
   page would not have it; the app does not make one.

## Consequences

- A project moves between surfaces as one file, and the archive one surface writes is the archive every other writes.
- A save costs a reopen and, for a calculated project, one more calculation and write; never one per frame.
- Pages are built per project, so the first visit to a page after opening shows it pending for a moment.
- miniz joins the components edi ships (DEPENDENCIES.md).

## Alternatives considered

| Alternative                                                                        | Verdict (why rejected / deferred)                                                                                                                            |
| ---------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Keep Qt's private zip classes in the web app                                       | Rejected: the core, the command line and Python cannot use them, and two archive implementations drift.                                                      |
| zlib with a hand-written zip container                                             | Rejected: more code to own than miniz, which brings both.                                                                                                    |
| Archives with one top folder, as the web app wrote them                            | Rejected for writing: members relative to the folder are what Python's `zipfile` and other tools produce from it; both layouts are still read.               |
| Separate *Open a project folder*, *Export project* buttons beside Open and Save as | Rejected by the owner (2026-10-25): six buttons whose differences are unclear; one Open and one Save as, with a format and a copy choice, do both jobs.      |
| Save the open project's unsaved changes into an export                             | Rejected for the command line and Python: export writes the project as saved, as the folder does. In the app, *Save a copy* writes the project as it stands. |


### 2026-10-28: Open publication belongs to its original replacement

The assistant port made Session replacement return actual publication/currentness. Ordinary
Open/Open-copy now propagate that result; a false result may follow a genuine partial adoption.
Original receiver/target/replacement identity also fences archive/read-only/example/web location
bookkeeping and failure notifications. A stale outer Open cannot decorate a successor with its
origin, location or error, nor delete staging after another actual replacement. Unadopted local
candidates can be retired, while actual adopted state is never rolled back to manufacture no effect.

The original complete-only GUI Open policy below is superseded by the owner's construction-state
roundtrip requirement (2026-10-28). FIRST load_project now has an explicit Construction role for
ordinary Session Open/Open-copy and Text scratch reload. Saved empty, structure-only and
not-yet-loaded experiment states restore their actual members, with no placeholders or promised
unserialized UI selection. Present data/grid/category/scan/template/relation content and held
structure links still pass the original parser/integrity checks. This is distinct from saved-value
readback, whose prior reference policy is unchanged. The original default load_project overload,
Python/CLI consumers and strict captured assistant-result loader retain complete-model semantics.
Folder/project-record/archive, read-only/example/web/recovery and session restoration converge on
the same ordinary Session role. The older app6 refusal identified that former completeness policy,
not writer corruption. Actual partial-state roundtrip/tab qualification remains required.

Picked-file and stored/recovery Open answers share that same guarded webOpenAnswer continuation.
Recovery marks only its actual successfully adopted current target unsaved. Shared openRequest
checks receiver/project/request again after setLastError notifications, and a stale/duplicate
answer never removes an accepted or successor's staging root. Only a still-current failed parse
with genuinely unadopted local staging may clean it up; no false publication result is rollback.

Replacement cleanup proves filesystem independence as well as currentness. The existing archive
owner exposes, read-only, the exact recorded ancestor its remover would delete; Session retains
that ownership while any current project/file/scan/data/retained-result closure still uses it.
Canonical ancestors and filesystem equivalence cover same roots, descendants and alias spellings.
An unresolved closure keeps ownership safely; it never causes deletion or a scientific veto.
Actual pending Open source is part of that proof before outer archive/web origin bookkeeping,
including an archive inside an older root whose unpacked work folder is elsewhere. Retention is
cleanup authority only and does not give a successor another project's displayed origin or Save
location. Later independent replacement/closure reclaims genuinely unused registered roots.
Active retired publication stacks keep their reads until deferred destruction; cleanup retries
through the existing QObject lifetime. Session stops/deletes its owned model workers before
archive cleanup or QTemporaryDir member destruction, so automatic temporary ownership cannot
remove their backing files first. No directory relocation, new registry or whole-loader change
is introduced.


### 2026-10-28: live retirement and pending Open source lifetime

Retirement stops old presentation; only ProjectViewModel destruction closes its fit and joins
the Worker. Every live Session child therefore contributes its actual backing closure, including
idle retired models. Replacement preowns both old temporary-root obligations before callbacks and
a QPointer-based unwind obligation schedules an idle retired model even when publication is
superseded. Active publication scopes retain their original deferred destruction rule. Actual
destruction retries the existing root cleanup; final Session teardown still joins workers first.

An actual Open source stays in scoped Session ownership through the original caller's final
archive/web/location bookkeeping, including nested Open scopes and same-owner SaveAs callbacks.
Scope release removes only that original dependency and retries ordinary unused-root reclamation.
The actual current model's pathChanged writes also carry a Session-private identity. Open permits
its own workIn notification, but an additional genuine path write retires the old continuation,
even if the project pointer is unchanged. It cannot reinstall an old archive origin over a
completed SaveAs. Replacement/project identity, explicit SaveAs effects, loader completeness,
filesystem permissions and displayed origin policy remain unchanged.


### 2026-10-28: independent ordinary preparation copies

Read-only folder and bundled-example Open each prepare a fresh root through the
existing archive temporary owner. The Session remembers that root before copying,
and scope exit invokes its normal closure/lifetime cleanup. Repeated IDs or source
basenames never reuse/delete an old destination. Open-copy refuses an existing
target or a target physically beneath its source rather than removing that tree.
A failed preparation leaves the original current backing and worker untouched; an
adopted or still-live model retains its actual new root until ordinary release.

Example identity, read-only source, demo path masking and SaveAs behavior keep
their original presentation and normal adoption owners. The old shared fixed-name
QTemporaryDir destination is replaced by the same registered temporary owner used
elsewhere in Session, with no second directory registry, loader or science rule.

### Verify the final adopted value/s.u. state

Review126 (hub `826f6a232d4689509f3872785d442e509f55cca9`) records successful ordinary Save with current La0.5/s.u.83 while the original structure file holds1(83). The native nonzero IUCr fallback had crossed its own half-rounding boundary, so the second serialization changed the first adopted value. The shared native formatter is corrected at that FIRST owner; app file-value/SU and Text still use it, with no number shadow store or assistant formatter.

The FIRST adopt_saved_project additionally checks the final original files after its rewrite, through the same SavedValues reader used by ordinary adoption. Exact parameter identities, numeric values/s.u.s and the separately adopted bank setting must agree with the current model under that original reader's relation semantics before success returns. It is an actual persisted readback, not equality of formatted strings or a scratch export. A project without results and without a rewrite already has its initial readback; changed/incomplete projects retain that original load role, not a new whole-project requirement. Calculated projects retain the original deferred-estimate recalculation/agreement refresh and failure restoration. A final mismatch is an ordinary Save failure with its existing partial-file/unsaved handling; it is never marked saved or silently refitted.

An optional profile coefficient the project leaves unset is not written, and reading the file gives it the profile's declared default (0, or 180° for the Bérar–Baldinozzi limit). The check counts such a slot as the same project rather than a changed parameter list; every other parameter must still match.

Normal current Save, Save As, folder/ZIP and Save a copy already pass through these original core owners (a copy adopts its own temporary project, not the live original). Native const/adopting writer, Text and optional file-value consumers share the central pair fix. No retry loop, scientific veto, fitted-value seed, extra permission or model-quality conclusion is introduced. The large uncertainty remains unresolved scientific information. Actual disk/current/calculation agreement and ordinary pair/half-boundary/incomplete behavior require independent qualification; this source change alone does not establish it.

### Completed relation semantics in Save-value readback

FIRST private SavedValues readback now completes dependent values through the
existing complete_relations native applier before adoption or final comparison.
A cubic independent axis may have an s.u.-rounded token while redundant tied
axes have ordinary fixed-value precision; recalculation correctly restores those
tied axes from the saved independent value. Comparing that completed live state
against uncompleted redundant tokens can falsely fail the exact final check.
The same reader role now supplies completed values to both stages, without an
epsilon, retry loop, second formatter, refit or skip of the final check.

Independent values and all written uncertainties retain the exact final-file
comparison. Declared/symmetry dependents come from the same original native graph;
invalid relations still refuse. Ordinary construction/strict Open parsing and
CIF intake remain unchanged; this is only the existing private Save/adoption
reader role. Uncomputed/incomplete Save still uses its original native supported
model/relations, not a complete-data requirement. The paired owner reports support
this candidate with differently spelled tied axes and completed post-failure live
values; their original error/native SDK identity is absent, so exclusive runtime
cause and complete Save success still require the named-error discriminator and
both-mode/current/disk/calculation qualification.

### A partially adopted failed Save publishes retained state

FIRST the in-place adoption of a Save (since replaced by the staged save of ADR-0069, whose publication cannot
leave a partial adoption) owned a PublicationScope through both success
and failure. Its failure retains the original error/partial-write/dirty facts,
then uses ordinary parameter/Text/cache/report publication for the actual retained
values. Existing experiment/structure stale-frame owners invalidate only native
calculations/geometry whose original input proof no longer matches; the last
frames may remain visible as noncurrent. No calculation, fit, write, Undo or
fictitious rollback is triggered by this settlement.

Retirement is checked after each callback-capable publication and prevents old
work from touching a successor. If that presentation itself fails, original cached
Text exports are invalidated and the existing publication-failure fence retains
the first Save error. Normal current/direct/fresh/archive/copy staging paths retain
their original owners: failed staging copies do not mutate the original live model;
any live partial adoption received this same settlement. Actual
fault/copy/currentness/publication qualification remains required.


## Native browser-storage persistence policy

WebStorage now owns the first browser persistence rules previously inside its EM_JS adapter: place-key formatting; per-place write/drop sequencing; project-owned document classification; stale worker file/directory and folder-obsolete-file planning; saved/recovery/time record transitions; load destination selection; drop disposition; and list metadata projection. Its existing QObject/job owner holds the original per-place queue and known-file state. No second persistence controller, metadata store, cache or backend is introduced. Session/project save/open/recovery ownership remains unchanged.

The existing Emscripten val bridge passes actual browser values and opaque handles, without JSON-normalizing records. Native policy controls the original property/primitive operations, truthiness, Date.now points, UTF-16 path identity and output metadata. A one-operation browser-realm addition adapter preserves default-hint coercion for key/path concatenation; native code alone chooses operands and order, and it performs the first key concatenation before reading Math.random. No mutable String-global normalization is added. Known filename collections contain only the original UTF8ToString/FS enumeration strings, with first-occurrence Set ordering retained natively. Browser adapters retain the platform's IndexedDB/OPFS/permission/chooser/FS/worker I/O and actual opaque handles; small array mappings only marshal filenames or dispatch each actual record to its native projection. The worker writes first, enumerates afterward, sends only path/kind metadata to the main-thread native retention planner and applies its reverse-order removal list. Native known-file state advances only after every obsolete-file removal succeeds.

Per-place queue selection is native, using the same null-terminated UTF-8 transport key the original browser queue received, so distinct native spellings that crossed that boundary as the same browser key still serialize together. Browser promise turns only launch stored opaque I/O callbacks and report settlement. Settlement releases the next native-selected job independently of answer delivery, with the original ordering of promise reactions; failed jobs cannot wedge a place or overtake later writes/discards. Answers still enter Qt on the original queued connection. Worker planning replies have their original job ID and a transport-only resolver, not a policy store or a new runtime. Existing worker bootstrap remains browser worker installation, with no code-string policy interpreter.

A separately identified prior defect is corrected: OPFS drop suppresses only NotFoundError. Every other lookup/remove refusal propagates and cannot delete place metadata or report success. If an earlier recovery removal is already proven before a later whole-place removal refuses, the record is retained and its recovery flag is updated only for that proven removal; the original removal refusal remains the reported cause even if recording that partial progress also fails. Normal successful removal order is unchanged. The original distinction in removePath is the first precedent; queue-liveness settlement is not an I/O-error suppression rule.

Browser persistence source completion is subject to normal WASM compilation, reload/recovery/save/partial-refusal/ordering/worker checks and repairs. The previously stated source-completion boundary excluded genuine host bootstrap/I/O; it did not exempt these portable persistence rules, which are now native.


## Incubation controllers belong to individual engines

FIRST configure_engine already composes an independent Session for each accepted
QQmlEngine and rejects repeated composition. The page incubation controller must
have that same per-engine scope. The previous static PageIncubation was attached
to every engine. Pinned Qt's setIncubationController changes the controller's
reverse engine pointer without clearing another engine's old forward pointer.
Thus configuring B after A left A pointing at a controller that drove B; retiring
B could null that controller while A still had pending asynchronous pages.

Each accepted engine now gets its own PageIncubation parented as a QObject child.
Qt does not take controller ownership in setIncubationController; QObject
parenting supplies that ownership. No controller is shared or restored onto an
older engine. The existing QTimer (1 ms between slices), one timeout connection,
incubateFor(50), page order and readiness protocol remain unchanged on desktop and
WASM. The timer starts with the first unfinished object and stops at the tick that
finds none. There is no event pump, observer, reattachment
hook or longer readiness deadline.

Pinned Qt destroys QObject children in QObject's destructor body, before its
private-data scoped pointer is destroyed. Therefore the engine-owned controller
normally retires before QQmlEnginePrivate. Its timer member is destroyed before
its QQmlIncubationController base; the base detaches its native engine link while
that private data still exists. If detached earlier, its null reverse pointer
makes that step a no-op. QQmlEnginePrivate's later destructor also clears any
remaining controller link. No callback is installed on a partly destroyed engine.

The static-link defect is established by native source, not by a claimed cause
of the observed status timeout. Independent engine A/B ownership, asynchronous
liveness through either destruction order, explicit replacement/detachment and
ordinary one-engine workflow verification must precede acceptance. Existing
Session/model/currentness, page cancellation and readiness gates remain intact.


### Existing unsaved-work choices have native view identities

FIRST is Main's ordinary unsavedChanges Save/Discard/Cancel guard and its Save-as
counterpart: saveAsChoice exposes the actual standardButton(Dialog.Ok), and the
existing opened callback names that original item saveAs.accept. The unsaved
choices now follow the same view-identity principle using declarative bindings:
while the original dialog is opened, its actual native Discard, Save and Cancel
buttons are named unsavedChanges.discard, .save and .cancel, and its existing
header label is named unsavedChanges.title. Null/missing native buttons stay
unnamed; no alternate control is created. Normal Binding target/when retirement
restores prior names when inactive or retargeted.

Qt's standardButton API returns the existing standard button or null, without
opening, pressing or constructing one. The title remains the actual translated
header, and the dialog's flags/order/labels/layout/roles/availability, native
pointer handling and original accepted/discarded/rejected continuations remain.
This is metadata on the real controls, not a second input/action path or a new
backend/export. The existing read-only named geometry hook can report the real
visible title/button and its scene rectangle; physical input still has to reach
the original offered choice. Closing/dismissing the guard is not a Discard
receipt, and Reset never bypasses unsaved work merely because the browser lacks
an accessibility node. No missing browser accessibility subtree is claimed fixed
by naming: its Qt/WASM role/lifecycle propagation is a separate platform issue.

### No garbage is collected while a workflow page loads

Qt 6.11.2 collects QML garbage in steps of about 5 ms, between which other work runs, so between the slices of a page
too. With such steps forced on Linux, a `Connections` of a page had lost a handler's function when the page was
completed, and the app crashed in the same call as at Start on macOS. Qt 6.11.3 checks for the missing function
(QTBUG-148459), which leaves the page without its handler.

The controller therefore holds collections back while one of the five workflow Loaders is loading, or one of the four
of the Project page's tabs Extra, Info, Tools and Settings, which are built after it. It reads their state at each turn of its timer, so a page that is finished, fails or is let go ends the hold in the same way. A hold
also ends after 30 s, or once the engine's memory passes 512 MB, and that preparation then holds nothing more. The
next project's pages start with limits of their own. The Project page stays when the project is replaced; if it is
still loading then, the hold goes on without a gap. Whatever else is built in slices (figures of the Report, rows of a
list) does not hold collections back, so scrolling never waits for one to be finished at once.

A page let go before it was finished is deleted once every page has let go of the project and before the next one is
announced, not in a handler of that signal: Qt ends the program when an object is deleted while a handler of its own
runs. Left to the event loop, its bindings could still reach a part of the engine that is already freed. The same
holds for a tab of the Project page, which stays: a tab still being built lets go of what it had
and is built anew for the next project, or for none. A button that opens or closes a project does so on the next turn
of the event loop, never in its own handler.

A collection that is running when a hold begins is finished first, in one go. Afterwards collections go on in steps, with
both of the engine's marks as they were. Running every collection in one go was tried and dropped: it stopped the window
for up to 0.3 s while a table was scrolled. This writes fields of Qt's private memory manager (`qv4mm_p.h`). The hold
is in effect only where the app is built with Qt 6.11.2 and runs with it. With any other version it is off, though its
code is still compiled and may need a change there: check it again, or drop it.

## Scans before the first Save

An archive opened without a writable save destination still owns its extracted
temporary tree. Sequential and independent fits read and write their scan state
there until Save chooses a destination. A saved project's path takes precedence;
otherwise scan execution, result indexing and the app's scan state use the archive's
retained root. With neither root, the operation refuses instead of using the current
working directory. This follows the existing archive source-root rule used by Save.
The project's save path stays empty: fitting is not an implicit Save and does not
rewrite the source archive. Desktop Examples and browser-memory projects use the
same core rule without requiring persistent browser storage or a filesystem picker.

The scan's final dataset refresh runs after FitViewModel releases its presentation
fence. It uses the ordinary projection/edit path at that point, so a legitimate
internal refresh cannot trigger the same refusal used to block reentrant external
writers while results are being published. The publication fences remain unchanged.

## Opening progress across online Examples

The same status-bar indicator starts when an Example is requested, including
catalogue lookup. Unknown transfer size shows moving stripes and Loading project.
The collection's declared size and the transport's received/total bytes drive the
download label and the first third of the bar. Existing page-building progress
fills the remaining two thirds; local opens keep their ordinary page fraction.
The bar matches the fitting indicator's height. Completion, failure and project
replacement retire the request, and stale byte callbacks cannot update a successor.
Size/digest checks and ordinary project-open ownership remain unchanged. Local
fixture reads use the same optional progress callback as HTTP and browser fetches.


## Retired-project cleanup owns only that project

The original replacement path drained every posted DeferredDelete event to free old model/page
objects between synchronous opens. When replacement is called from a completed web download, that
can destroy the active network reply before its transport callback returns. The multithread web
build stalls while opening another example; unrelated queued objects can be destroyed too.

Flush only the retired ProjectViewModel's own deferred deletion. Its model graph still disappears
before replacement returns, preserving bounded ownership for repeated opens. Other objects and
released QML items follow their normal event-loop lifetime. Keep publication-depth and edit guards,
request identity and temporary-root retention intact. Apply this shared Session rule to desktop and
both web kits rather than changing calculation threads or one download route.

The regression exercises actual Session replacement with another owner's queued deletion: the old
project must be destroyed immediately and the unrelated object must survive until its own event is
processed. Use local recorded catalogues; no service request or replacement scientific reference.
The existing trial-lock suite runs this check on every native installer platform. Browser repeated
Open remains a separate real-flow qualification.

- [Qt posted-event receiver scope](https://doc.qt.io/qt-6.11/qcoreapplication.html#sendPostedEvents)
- [Qt network reply completion lifetime](https://doc.qt.io/qt-6.11/qnetworkreply.html#finished)


## Native project picker handoff

On desktop, accepting Folder or Zip records the chosen picker in the native UI owner. Only after the choice
dialog has closed does it queue that picker's native `open` call. A native file panel must not open while the
choice popup is still closing or its QML acceptance callback is on the stack. The pending picker is weakly held
and consumed once; cancelling the choice opens nothing. Both Folder and Zip use the same handoff. Browser
pickers keep their direct user-gesture call, as required by browser file access.


## In-process native file choosers

The owner reverted chooser process isolation after testing it: its extra application icon is unwanted. Every file
and folder picker again uses the original Qt Quick FileDialog or FolderDialog in the main application, with the
platform's native panel. The helper-only entry point, broker, notice, cancellation shortcut and process tests are
removed. The queued native project-picker handoff above remains in place. The earlier macOS File Provider wait
is an external panel-service issue; no alternate picker or speculative provider workaround is introduced here.

A processed scan's stage can generate analysis/scan-run.json even when no earlier run record exists. The staged
save records that actual write before sealing its carried-file receipt, so its own output is not mistaken for
an unexpected added file. Existing carried files still undergo the ordinary receipt checks. The save sequence's second
write (after the read-back) can update the carried run record's template digest too; the files it reports join
the same list, so a scan fitted first as one dataset and then as a scan still saves.

- [Qt QFileDialog native platform behavior](https://doc.qt.io/qt-6/qfiledialog.html)


Historical saved-byte checks validate later declared stop-rule sets before their
older layout comparison. They retain the original whole-file hashes and reject
changed, duplicate, unknown or mixed stop declarations. Projection removes only
the independently checked later field; it neither substitutes numerical output
nor asserts fitting-policy equivalence.


Browser creation qualification follows the existing unsaved-changes guard before
entering a new project name. It observes either the real guarded action or the
rendered name input, uses the actual Discard pointer when guarded and requires
the guard to retire before continuing. No test setter clears the current project
or bypasses the guard; malformed, ambiguous and out-of-viewport controls still
refuse. The prior native-picker case intentionally leaves an edited project,
which makes this transition part of the sequential browser test lifecycle.


The same browser guard handoff applies to both Create and Open. Routing tests
leave edited projects behind after real import/cancellation/Undo actions; the
next Open must resolve the genuine unsaved-changes prompt before expecting its
Folder/Zip choice. One shared observer handles both actions, gives the guard
priority over underlying controls and rejects unexpected geometry errors. No
chooser event can be used as evidence that an unresolved guard was bypassed.


The browser request observer waits for the selected Project page's actual group
to enter the viewport after tab selection, before using its controls. Screenshot
stability alone can precede the start of a page transition. Trusted pointers still
use the unchanged fresh geometry, container and viewport refusal checks. Runtime
exceptions retain the current action in their evidence; no exception is filtered
or cleared when a scenario advances.


Load-menu section titles own a named, nonfocusable accessible Heading; their
painted label is ignored to avoid duplicating that name. The shared component
covers all Load menus. Qt 6.11's WebAssembly menu-accessibility handler focuses
its first accessible child on PopupMenuStart, so an unnamed generic heading can
leave that child without an HTML element. The title remains noninteractive and
real menu items retain their ordinary keyboard/chooser behavior. Actual browser
qualification continues to reject every runtime exception.

Pinned upstream source:
[Qt 6.11.2 QWasmAccessibility](https://github.com/qt/qtbase/blob/v6.11.2/src/plugins/platforms/wasm/qwasmaccessibility.cpp).

## The recovery copy

On the desktop, an untitled project that has changes is kept as a recovery copy 3 s after its last edit, once no fit
runs, the same timing the web app uses for its own copy (decision 9). The copy is a normal project folder,
`<app data>/recovery/<id>/project`, written by `save_project_copy` with all digits of every value, so it can be
fitted again after opening. Links in it are absolute, because untitled work has no folder of its own. No new file
format.

- **One entry, one owner.** The open untitled project has one entry: its id, its lock, one writer thread and a
  closed flag. The lock is the file `<app data>/recovery/<id>.lock`, held through the operating system, so an app that
  is killed lets go of it. Each write is saved whole into a folder of its own beside the copy, off the GUI thread. It
  is then put in place by two renames, the copy to `.earlier` and the new folder to `project`, while the entry's mutex
  is held. A stop between them leaves `.earlier`, which the next start renames back. A stop leaves the earlier copy or
  the new one, never a mix. An entry whose earlier copy cannot be put back is kept and not offered.
- **Deleted** by a published naming save, or after Don't save once the project is certainly replaced (close, Clear,
  another project, a tutorial's Keep working) or the app quits, or by Discard. Closing waits at most for the two
  renames, as it holds the mutex: it writes the empty file `<id>.closed` beside the lock, then sets the flag. The
  entry's thread deletes nothing before the flag, and a write that has not reached the renames puts nothing in place
  after it. A start that finds that file deletes the entry and never offers it, whatever a stop left in it. When the file cannot be written, closing says so: Discard shows the
  message and the log names the folder. The folder is renamed to `<id>.gone` and removed on the entry's thread, then
  the mark, and the lock goes last. A `.gone` folder a stop left is removed at the next start, on a thread of its own.
  A tutorial that sets the project aside keeps its entry with it.
- **Offered** at the next start, newest first, if the app can take the entry's lock; an entry another app holds is not
  offered. The lock stays held while the question is open. Open loads the copy as an untitled project with changes and
  an empty history, and the entry becomes that project's own. Discard deletes it. Not now lets go of the lock, and the
  copy is offered again at the next start. A copy that does not load stays, and the message names its folder.
- A stop between a naming save and the deletion leaves the copy, which is offered once more. That never loses data.
- Named projects keep no recovery copy. Tests and screenshot runs use a fresh data folder.
