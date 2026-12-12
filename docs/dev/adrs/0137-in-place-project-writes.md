# 0137. In-place project writes

- **Status:** Accepted
- **Date:** 2026-12-12
- **Implementation:** ✅ crysta `output::replace_files` (`crysta/project_output.hpp`), called by crysta's calc, edi's
  `replace_project_files` (core) and `edi._project_output` (Python); archive saves in `core/src/project_archive.cpp`
- **Priority:** High
- **Forward constraint (binding on new features):** a command that replaces files of an existing project writes them
  as one set through `replace_files` (Python: `edi._project_output.write_project_files`). It never stages a file
  under a fixed name of its own, and never keeps a backup where another writer could reach it.

## Context

In-place calc writes the calculated series into each experiment document. Each fix for one failure brought the next:
files replaced one by one left a project with series from two runs when a later file was refused, and the rollback
that followed used fixed `.tmp` and `.old` names, so two runs on one project could publish each other's text or
remove each other's backup. Archive saves had the same shared draft name. The same design question kept coming back
in a new place, so it is decided once here. It extends [ADR-0039](0039-project-output.md), which owns how a single
file is written, and follows crysta's results publication, which already writes a set of files under one lock.

## Decision

1. **One writer at a time.** A write set holds the project's write lock from its first file to its last. The lock
   is kept outside the project, as crysta's results publication lock is: the project folder itself on POSIX, a file
   named by the folder's path in the user's local application data on Windows. Nothing is written into the project
   to hold it.
2. **Private to the run.** The new texts, and the files they replace, live in a run folder of this writer's own
   (`.crysta-write-<random>`) inside the project, so they are on the same disk as their destinations and no other
   run can reach them.
3. **All or nothing.** A journal in the run folder says the set is `prepared` while files move and `committed` once
   every file is in place. A refusal puts every file back, carrying on past a step that fails, and the message names
   any file it could not put back and the run folder that keeps its earlier contents. A link the set made a folder
   of its own is put back as a link. The next writer, holding the lock, settles a run folder a crash left: before
   the commit every file goes back, after it the folder only goes.
4. **What it saves is what it calculated.** Calc reads the project's documents before it loads the project and
   builds each new text from those bytes; another file that changes during the load refuses the run. When it
   writes, the set compares each document with the bytes it was built from (`based_on`). A document that changed
   is replaced only if its new text, made again from what the document holds now (`rebase`), is the same: the
   change was all in the calculated series this calc rewrites, as when two calcs overlap. Any other change refuses,
   so one run's results never land on a document another writer has edited. A fresh `--output` copy compares the
   source as both of its reads saw it, following linked folders. A writer's run folder is never counted as a change.
5. **One file is a set of one.** `replace_file` writes through the same set, so every writer of project files,
   Save included, takes the lock and uses private names.
6. **Archives.** An archive save writes its draft in a folder of its own beside the archive and renames it into
   place; only the last rename differs between replacing an archive and making a new one.

## Consequences

- Two calcs on one project run one after the other instead of mixing. A command waits while another holds the lock.
- A crash leaves a run folder that the next write of the project settles. Until then the project may hold the new
  files of a set that had committed, or the old ones of one that had not, never a mix.
- A link the set turned into a folder of its own stays a folder after a crash; the project reads the same files.
