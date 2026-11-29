# 0109. Replacing the Maintenance Tool's own files during an update

- **Status:** Proposed
- **Date:** 2026-11-27
- **Implementation:** ⬜ Not implemented
- **Priority:** High

## Context

Since [ADR-0106](0106-versions-and-checksum-updates.md) an update replaces the Maintenance Tool. On macOS an
operation of the tool's component swaps the signed bundle in with two renames and keeps the installed one as
`MaintenanceTool.app.old` until the update has succeeded, and the app puts a kept bundle back when it finds no tool in
place. The owner asked on 2026-11-27 for four things that design did not give:

1. **Coordinated recovery between the app and the update.** The app decided whether an update was still running from
   the process named in the backup's mark. A tool force-quit during the swap leaves its shell running, so the app saw
   a dead process, put the backup back, and the shell then moved the new bundle into the restored one. The mark's
   start time was local time, so an app in another time zone read it as a reused process number. Two app instances
   could both restore and leave neither a tool nor a backup.
2. **Rollback proven on every system.** The installer check proved it strictly on macOS only.
3. **The Linux tool's libraries.** The Linux tool loads its Qt libraries from `installer-runtime/`, which the app
   component carried. An update first undoes the operations the installed release saved for that component, which
   deletes the old runtime, then unpacks the new one; when it then fails, its rollback deletes that too, and the tool
   can no longer start (measured on CI: `libxkbcommon-x11.so.0` missing).
4. **Nothing left behind after a successful update, whichever tool drove it.** An update driven by a 2026.11 tool runs
   that release's control script, which does not remove the backup, and the swap removed the staging folder only when
   it was empty. The owner's Mac kept both after an update from 2026.11.27. On Windows the staged
   `maintenancetool\MaintenanceTool.exe` was never removed.

The macOS bundle and the Linux runtime are the same thing to an update: a folder the tool needs, which the tool's own
update replaces while the tool runs. So the runtime takes the bundle's design rather than a second one.

## Decision

1. **One lock for every writer of the tool's files.** The lock is `<target>/.MaintenanceTool.lock`, an empty file that
   stays between runs, since deleting a lock file that others may be locking races. Every writer holds an exclusive
   lock of the `flock` family on it:
   - The swap, undo and cleanup scripts wait for it up to 60 s, through `/usr/bin/lockf -k -t 60` on macOS and
     util-linux `flock -w 60` on Linux, whichever exists. Each script runs itself again under the lock when
     `EDI_MAINTENANCE_LOCKED` is unset, setting it for that run, and passes the tool's process number from before
     that step as `EDI_MAINTENANCE_TOOL_PID`. A lock not taken in time exits 1, so a swap fails and the Framework
     rolls the update back.
   - The app takes it without waiting (`open`, then `flock(LOCK_EX | LOCK_NB)`). A busy lock means a writer is at
     work: the app changes nothing, still counts the installation as managed, and the Maintenance and Update actions
     try again. macOS `lockf(1)` takes a flock-style lock, so the app and the scripts exclude each other there as on
     Linux.

   The kernel releases a lock when its holder ends and when the machine restarts, so neither a killed tool nor a
   stopped machine needs a guess about who is alive. The lock belongs to the script, not to the tool, so a tool quit
   in the middle of a swap leaves the swap to finish under its lock.

2. **The run mark is kept apart from the lock.** `<item>.old-token` holds `<token> <tool pid> <tool start time>`, the
   start time read with `ps -o lstart=` under `TZ=UTC0 LC_ALL=C` the same way in the swap and the undo. It answers one
   question: did this run keep the backup. The undo of the same run matches it and puts the backup back; a later
   update undoing the saved, committed operation never matches and changes nothing. The app never uses the mark to
   decide whether it may put a backup back; it reads it only before a cleanup (decision 5).

3. **One swap, undo and cleanup for two forms.** The scripts take the item and a probe, a path inside the item that
   exists only when the item is usable:

   - `maintenance_swap.sh <target> <token> <item> <probe>`
   - `maintenance_restore.sh <target> <token> <item> <probe>`
   - `maintenance_cleanup.sh <target> <item> <probe>`

   | System | `<item>` | `<probe>` | The tool's binary |
   |---|---|---|---|
   | macOS | `MaintenanceTool.app` | `Contents/MacOS/MaintenanceTool` | the item itself, signed on its own (ADR-0091) |
   | Linux | `installer-runtime` | `dependencies.json` | written by the Framework from its own binary |

   The tool's component unpacks the new item to `<target>/maintenance-update/<item>`, and its `Execute` operation runs
   the swap with the undo as `UNDOEXECUTE`. The staging folder's name differs from the tool's even on a case-insensitive
   disk: releases before used `maintenancetool`, which such a Linux disk cannot hold beside `MaintenanceTool`. Before
   the Framework unpacks anything (`beginInstallation`), the component's script has the swap, with `claim` as its last
   argument, write `claim <pid> <start>` for the running tool into `maintenance-update/.claim` under the lock; without
   it, or without the tool's start time, the update stops there. The swap likewise marks nothing without the start time,
   which alone tells the tool from a later process with the same number. Under the lock the swap moves `<item>` to
   `<item>.old` with the mark beside it, moves the staged item into place, and removes `<target>/maintenance-update`
   with whatever is left in it, such as a Finder `.DS_Store`. It can run again after any failure, and a failure puts the
   kept item back before it exits 1. A backup with another mark goes only while a usable item is in place; otherwise it
   is the only copy, left by an update stopped between the renames, and the swap keeps it as its own. On Linux the
   operation runs on a first installation too, where there is no item yet and the swap just moves the staged one in.

   On Linux the runtime leaves the app component. The tool's component (`org.easydiffraction.app.maintenancetool`)
   now exists there too and carries only `maintenance-update/installer-runtime/`, so every system's release carries the
   tool's component. Since the runtime is never unpacked in place, no undo deletes the runtime in use: a rollback puts
   back the runtime the same run kept.

   Windows has no shell and keeps ADR-0106's path: the component's script calls `installer.setInstallerBaseBinary` on
   the staged tool and the Framework replaces the installed tool once it quits. The Framework writes
   `MaintenanceTool.exe.new` from the staged tool as the update's tool quits, deletes it, and renames the new tool into
   place once the tool has exited (`writeMaintenanceTool` in Qt Installer Framework 4.11), but goes on when it cannot
   delete it. The component's script hands it to the Framework as decision 9 sets out.

4. **The app puts a kept item back.** On start, and before Maintenance or Update opens the tool, the app takes the
   lock; when it finds no usable `<item>` but a usable `<item>.old`, it moves the kept item back and removes its mark,
   leaving any staged item for a retried update. The lock alone decides; the mark plays no part. This holds for the
   bundle on macOS and for the runtime on Linux, whose tool cannot start without it.

5. **Cleanup after a successful update, in three layers.** `maintenance_cleanup.sh` removes `<item>.old`,
   `<item>.old-token` and `<target>/maintenance-update` under the lock when `<item>/<probe>` exists, and nothing
   otherwise; it also removes a `maintenancetool/` an older release staged into, when that is a folder and not the
   Linux tool itself on a case-insensitive disk. After a rolled back update it runs with `release` instead: it drops
   this run's claim and the staging folder if nothing else is in it.
   - The swap removes the staging folder as soon as the new item is in place.
   - The tool component's script runs the cleanup on `installer.installationFinished` when an update has succeeded,
     and the release when it has not.
     Component scripts come from the repository being installed, so the new script runs inside an older tool too.
     This is the only cleanup during an update: the control script no longer removes the backup itself. It has to wait
     for that signal, since the backup is the rollback's until the update has succeeded, and the Framework has dropped
     the rights it gained for a protected folder by then. So the script records in `beginInstallation` whether the
     update holds such rights, and takes them again for the cleanup: the Framework keeps its elevated helper running,
     so this asks nothing (`RemoteClient::setActive` in Qt Installer Framework 4.11). The app component's script does
     the same for the runtime copy (decision 8).
   - The app runs the same cleanup at start on macOS and Linux, under the lock and with two more guards, since an
     update unpacking holds no lock. It leaves `maintenance-update/` alone while the tool its claim names runs,
     whatever the folder holds yet; a folder without a claim, or whose tool has exited, is left over and goes. It
     removes `<item>.old` and its mark only when the tool the mark names is not running. For both it reads
     `<pid> <start>` and compares the start time with `ps -o lstart=` under `TZ=UTC0 LC_ALL=C`, as the scripts do, on
     Linux too. A wrong "running" only skips a cleanup that the next start tries again.

   During the one update that brings this decision an older tool still runs its own control script, which removes the
   backup without the lock once the update has succeeded. That removal and the new cleanup remove the same files and
   either may come first, so they overlap harmlessly.

   On Windows the update leaves no staged tool in the installation (decision 3), and the app component's script
   removes the `maintenancetool\` folder releases before staged into in `beginInstallation`, before anything else
   changes. The update holds the rights it gained for a protected folder such as Program Files there, and a folder that
   cannot go stops the update with nothing changed, where a failed operation would let the user ignore it. The app
   component is in every update, the tool's only when the tool changed. The app touches no Windows staging: it cannot
   tell whether an update in another session needs it, and without it the Framework would write an unsigned tool
   (ADR-0091). The command that removes the old folder runs `cmd.exe` in the installation folder and names only the
   folder, so no part of the folder's path, which may hold characters `cmd.exe` expands, reaches it.

6. **Purge.** On a successful uninstallation the control script removes `<item>.old`, `<item>.old-token`,
   `maintenance-update/` and `.MaintenanceTool.lock` (on macOS an older `maintenancetool/` too), and on Linux
   `installer-runtime/`, which no operation owns any more; the uninstalling tool has already loaded its libraries. On
   Windows it removes only a lock file, if one is there.

7. **Accepted window.**
   - *An app built before this decision, running during the one update that brings it.* It does not take the lock and
     still reads the mark, whose start time is now in UTC, so outside UTC it can read the mark as a reused process
     number and take the backup in the moment between the swap's two renames. The window lasts milliseconds, once.

8. **The first Linux update off a release whose app component carries the runtime.** Qt Installer Framework 4.11 runs
   that release's saved undo of the app component before any operation of the new release, which deletes
   `installer-runtime/`, and a rollback undoes only the new release's operations. The Framework calls each component
   script's `beginInstallation` before that undo, so the app component's script keeps the runtime there, and stops
   the update when the copy or the lock fails, before anything has changed:
   `maintenance_swap.sh … copy` puts a copy of a usable runtime (hard links where `cp -l` works, a plain copy
   otherwise) at `installer-runtime.old`, marked for this run as in decision 2. `maintenance_restore.sh … copy` then
   settles it: the copy goes back when no usable runtime is in place and is dropped otherwise. It runs as the app
   component's first operation and that operation's undo, and on `installer.installationFinished` after a success or
   a rollback, so a failure anywhere after the undo, an unpacking error included, leaves the original runtime. A swap
   of the tool's component in the same update finds no usable runtime, takes the copy as its own backup, and its undo
   puts it back. After a successful update no copy is left, and no undo owns the runtime any more.
   An update offers only components already installed, so on Linux the app component depends on the tool's
   component: the Framework adds a missing dependency of a component it updates, and the first update installs the
   tool's component with the new runtime.

9. **The Windows handoff, step by step.** One file is handed over: the signed tool. It is staged in the installation
   folder `<target>` itself, under fixed names at its top level, so it inherits the installation's permissions: in a
   folder only administrators can write, such as Program Files, no process of the user can change the file between
   its check and the Framework reading it. `<D>` is the signed tool's SHA-256, which packaging writes into the tool
   component's script. The files:

   | Name in `<target>` | What it is | Who removes it |
   |---|---|---|
   | `MaintenanceTool.update.exe` (A) | The unpacked tool | Step 5b moves it to the recovery copy; 5a′ removes it; steps 1 and 6; the purge |
   | `MaintenanceTool.verified.part` | A copy being checked | Step 4 itself; steps 1 and 6; the purge |
   | `MaintenanceTool.verified-<token>.exe` (B) | This run's checked copy, which the Framework reads | The Framework once it has written the tool; steps 1 and 6; the purge |
   | `MaintenanceTool.exe.repair` | A copy put in place in 5a′ | Step 5a′ itself; steps 1 and 6; the purge |
   | `MaintenanceTool.expected.part` | A record being written | The move that publishes it; steps 1 and 6; the purge |
   | `MaintenanceTool.expected.staged.part` | A staged record being written | The move that publishes it; steps 1 and 6; the purge |
   | `MaintenanceTool.expected.staged` | The record an update stages where there is no record file (step 4): `<D>`, a line break, the update's release, and at most one more line break, judged by its bytes alike in the scripts and the app (at most 256). It counts as a record of `<D>` replacing none once the Framework has committed that release, which `components.xml` then lists, once, as the tool component's version, and only while there is no record file | 5b once the record is published; step 1 of the next update, which makes it the record when it counts; step 6 of its own run; the purge |
   | `MaintenanceTool.exe.new`, `MaintenanceTool.exe.tmp.<suffix>.<n>` | The Framework's final write and the tool it moved aside | The Framework; the app's recovery; the next update once its record is published (5b); the purge |
   | `MaintenanceTool.recovery-<D>.exe` | A committed update's checked copy of `<D>`, which the app puts in place if the final write failed | The app when it puts it in place; the next update once its record is published (5b); the purge |
   | `MaintenanceTool.expected` | The record, judged by its bytes alike in the scripts and the app: at most 256 of them, `<D>`, a line break, `<P>` (the SHA-256 of the tool it replaced) or `none`, and at most one more line break, in lower case. A byte-order mark or any other byte makes it no record | Replaced by the next update (5b); a first installation that fails (6); the purge |

   The first seven are one run's; a staged record that counts is the last committed run's until step 1 makes it the
   record. The rest are the last committed run's **recovery inputs**, which no later run touches before it has
   published its own record.

   **Ownership.** One writer works on the installation at a time, whoever runs it and from whatever session; the
   Framework's own run-once lock is per user temporary folder, so it cannot give this. The writer owns a named mutex,
   `Global\EasyDiffraction-Handoff-` and the SHA-256 of the installation folder's identity on its volume (the volume's
   serial number and the folder's file index), so every spelling of the folder, through a junction or a link, gives
   one name. A PowerShell started in the folder, the helper, takes the mutex with `WaitOne(0)` for the writer that
   started it, its parent. A mutex lives while any process holds a handle to it; an owner that ends without letting go
   leaves it abandoned while a handle remains, and an abandoned mutex is always busy (the asker that meets it owns it
   then and ends without letting go, so it stays abandoned for as long as a handle does). A mutex is not a file, so
   nothing needs rights and nothing is left behind. Any doubt takes nothing: no parent, no folder identity, no handle
   given. The same key and acquiring lines are in all three writers, and a packaging check compares the copies:

   - **A run** (installation or update), in `beginInstallation` before step 1, starts the helper with
     `installer.executeDetached` and stops if it did not start. The helper gives the run's process a handle of its own
     (`DuplicateHandle`), so a helper killed while the run goes on leaves the mutex abandoned, not gone; it opens a
     second mutex named with the run's token, which a synchronous probe waits up to twenty seconds for (any other
     answer stops the run before anything changes); and it waits on the run's process, through the Framework's final
     write and rename, then lets go. A wait that does not end with that process's end makes it end without letting
     go.
   - **A removal** does the same when the Framework sets it running, just before its first undo; the Framework checks
     for a cancel before each undo, and the undo list is never empty (step 4's operation is in it), so a removal that
     is not the owner is cancelled there. Before its finish callback the Framework starts its deferred deletion
     (`cscript` running `uninstall.vbs`, from the removal or, in a protected folder, from its elevated helper), which
     deletes the tool by name until it is gone and then the folder if it is empty (`RemoveTargetDir` is off on
     Windows), and which cannot delete the tool while the removal runs it. In the finish callback, while the removal
     still owns the installation, the control script stops that deletion: every `cscript` whose parent is the removal
     or its helper, with the removal's rights where an elevated one needs them, each proved gone; then it purges.
     Nothing of the deletion outlives the removal. After the removal's process has ended, its helper waits, with no
     deadline, while any deletion may still run (a `cscript` started since the helper, running `uninstall.vbs` or with
     a command line it cannot read, as when the stop failed or the removal was killed before its callback), then
     deletes the tool and the folder if it is empty, and only then lets go; if it cannot list the processes it ends
     without letting go. In a protected folder, where the helper cannot delete, the callback asks Windows to delete the
     tool and then the empty folder when it next starts, and logs it if Windows did not take either.
   - **The app** decides its recovery from one read of the record's bytes, and the SHA-256 it hands on is of those
     bytes. It gives its helper the whole carrying-out: the helper takes the mutex without giving the app a handle,
     checks that the record and the chosen files still have the SHA-256 the decision read (so a record published
     since, by an update that stopped before its clean-up, stops it; for a staged record, that no record file has
     appeared beside it), makes the renames (`[IO.File]::Move`, never a copy, to a name that must not exist) and lets
     go. Its inputs reach it in the environment, never in its command's text. Nothing of the app outlives its
     recovery, and the helper's death stops the renames. The app runs it off the window's thread, and reads whether
     the installation is managed before.

   The **retire command** deletes the first seven by name, never anything else, with the run's rights; with `strict`
   it fails when one of the first four is still there. Every command runs `cmd.exe` in `<target>` and names only these
   files, never a path. The tool component answers the Framework's dialog for a failed unpack or operation
   (`installationErrorWithCancel`) with Cancel, so such a failure rolls the run back: no Ignore lets a run go on
   without the signed tool, and no Retry is offered either.

   | Step | Who | What happens | When it fails |
   |---|---|---|---|
   | 1. `beginInstallation` | script | Takes the installation. An update must still find it installed (`components.xml`), a first installation must find none: a removal or another installer in another session may have finished since this run's folder page, and such a run gives up the handoff. In an update, a staged record that counts, with its recovery copy `<D>`, becomes the record where no record file is (written to the part and moved, never over a file); then the strict retire command. Registers B (`setInstallerBaseBinary`) | Busy, a changed folder, or a run file still there: the run stops before anything changes |
   | 3. Unpack | Framework | Writes A | Cancel: rollback (step 6) |
   | 4. Check, an operation without undo | script | A's SHA-256 must be `<D>`; A is copied to the part, whose SHA-256 must be `<D>` too, which is then renamed to B. A first installation then publishes its record (`<D>`, `none`) in the same operation, before the commit, so a committed installation always has one. An update publishes no record before its commit. Where there is no record file (an installation from before records), the same operation copies A to `MaintenanceTool.recovery-<D>.exe`, checks the copy, and stages a record of `<D>` and the update's release: if the update stops between its commit and 5b, that is how the committed release repairs itself, and until the commit it counts for nothing | No B, no staged record; Cancel: rollback (step 6 takes back a first installation's record, and this run's staged record and its recovery copy). With no undo, a later update or removal replays nothing that deletes the record |
   | 5a. A successful installation | Framework | Writes `MaintenanceTool.exe` from B byte for byte (nothing is appended on Windows) and deletes B | A failed write builds the tool from the Framework's own bytes (5a′) |
   | 5a′. Its `installationFinished` | script | With the installation's rights again: the installed tool must be `<D>`; if not, A is copied to the repair copy, which must be `<D>`, and only then moved over `MaintenanceTool.exe`; removes A | The installed tool is left as it was, and the user is told. The app never opens it: it is neither `<D>` nor the record's `none` |
   | 5b. A successful update, `installationFinished` | script | With the update's rights again. `<P>` is the installed tool's SHA-256 only when the valid record names it, else `none`. If B is `<D>` it stays registered. Otherwise `<target>\MaintenanceTool.exe\none` is registered, a path no file can have while the tool runs from `MaintenanceTool.exe`; the rejected B is deleted; the archives are unpacked again; only when each unpack worked is a copy published under a fresh name no file has and registered. The update is committed either way, so it publishes its recovery inputs in an order that keeps the published ones whole at every point: A of `<D>` moves to `MaintenanceTool.recovery-<D>.exe` (else A goes); then, only with that recovery copy, the record naming it; then a staged record and the last record's `.new`, `.tmp.*` and other recovery copies go. A registered copy alone is no reason to publish: if the final write failed after it, nothing would put `<D>` back | No recovery copy: the impossible path is registered and the last record and its recovery inputs stay as they are, so the Framework and the app keep the tool they name, and the user is told. A record that cannot be published: the same. A staged record stays, and repairs the committed release |
   | 5c. Final write, as the updating tool quits | Framework | Writes `MaintenanceTool.exe.new` from B, then deletes B | The Framework keeps the installed tool, `<P>`, though the update is committed. The app, at its next start, puts the recovery copy in place, moving the tool of `<P>` aside first. Without one, its status says, whatever later checks report, that the Maintenance Tool was not updated, that the previous one still works and that the next update, or removing EasyDiffraction and installing this release, replaces it |
   | 5d. Final rename | Framework | Renames `MaintenanceTool.exe` to `MaintenanceTool.exe.tmp.<suffix>.<n>`, then `.new` to `MaintenanceTool.exe`; checks neither | The app recovers by the record, owning the installation: with no tool in place, a `.new`, then a `.tmp.*`, then the recovery copy, each of `<D>`, else a `.tmp.*` of `<P>`, goes into place; with any other tool than `<D>` in place, a `.new` or the recovery copy of `<D>` goes in and that tool moves aside first, to come back only if the record names it as `<P>` and the second rename fails; an unrecorded tool is never opened and never moved back. It puts in place nothing whose SHA-256 the record does not name, and with no valid record does nothing. In a folder the user cannot write it asks for the rights only when the user opens Update or Maintenance, through `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe`, without holding up the window, and opens the tool only if it is then `<D>` or `<P>`. A refusal, a failed start, a failed restore and no answer within two minutes each end with their own message; an elevated app still running after the two minutes renames only through its helper, as the owner |
   | 6. A run that did not succeed | script | In `installationFinished`, with the run's rights again, only in a run that took the installation: an update's recovery copy of `<D>` goes only with a staged record, which is then this run's (step 1 left none); the retire command; a first installation's record goes too. Any other recovery input stays | A file still held stays until the next run's step 1 |
   | 7. Removal | control script, Framework | Takes the installation as above or is cancelled before its first undo; in the finish callback the deferred deletion is stopped and the purge deletes every name above; after the removal, its helper waits while a deletion may run and then deletes the tool and the empty folder | A deletion that cannot be stopped keeps the installation taken until it ends; a file still held stays, with the folder; in a protected folder the tool and the empty folder go when Windows next starts |

   **Opening the tool.** The app opens `MaintenanceTool.exe` only when a valid record names its SHA-256, as `<D>` or
   as `<P>` (a signed tool an update could not replace), judging the record's bytes by the same rule as the scripts.
   Where there is no record file, a staged record that counts names `<D>` alone. A committed first installation has a
   record (step 4), and an update publishes one at 5b; one stopped between its commit and 5b leaves its record, or
   where it found none, a staged record that counts, so the app puts its checked copy in place and opens it, with no
   other release. A missing or invalid record otherwise means its verification failed. Any other tool, such as the Framework's own bytes after a failed first installation, is
   refused with a message to remove EasyDiffraction in the system's settings and install it again.

   **The model check.** `app/tests/handoff_model_tests.cpp` encodes each row of this table as an operation and each
   rule above as a switch, and explores every interleaving of two writers in 17 scenarios: two updates (of a recorded
   installation and of one from before records), an update and the app's recovery (both), an update after a failed
   final write (with one fault, and alone with two), an update over unsigned bytes with no record, an update and a
   removal, two apps, the app starting during its recovery, the app's recovery and then an update, two first
   installations, a removal and a first installation, a removal and the app, the app beside a tool the record does not
   name, a record longer than its two lines, and one with a byte-order mark. Faults after any operation: the operation
   fails, the process is killed, the helper is killed or its wait fails, the record reader fails, the staged copy is
   lost at 5b with or without a working retry, the purge leaves a file, the callback fails to stop the deferred
   deletion, which may find the tool held or fail to delete the folder. The mutex lives while a helper, a writer or the
   app holds a handle; the deferred deletion runs from its start beside the removal and cannot delete the tool while
   the removal runs; the app decides before its helper takes the installation, and the record may change between its
   parse and a second read of its digest, as it could when the app read the record twice. In every state it checks that no two writers work at once; that the deferred
   deletion deletes nothing it did not remove; that the app opens no tool but a signed one its record names, puts
   nothing else in place, and never under a record a run published before a commit that did not happen; and that the
   scripts and the app read every record alike. A run that ends without success must leave the last committed recovery
   inputs as they were; once every writer has ended the installation must be free to take, the app must report it as
   managed, and wherever a tool opened at the start, and after a committed first installation, the app's recovery
   must leave a signed tool that opens, with no other release; a whole removal must leave nothing of what it
   removed, and a later clean update only its own files. `everyRuleIsNeeded` turns each
   rule off in turn and requires some scenario the design passes to fail without it. What the model leaves to the
   implementation: the kernel's mutex and handle behaviour, and the folder identity through junctions.

## How CI proves it

- `tests/fixtures/installer/check_maintenance_swap.py` runs the real scripts in the macOS and Linux installer jobs, for
  both forms: the swap and the same run's undo; a later run's undo changes nothing; the swap removes a staging folder
  holding a planted `.DS_Store`; the cleanup removes the backup only with a usable item in place. The app's recovery,
  ported with `fcntl.flock`, declines while a swap or an undo is paused under the lock (an `mv` stand-in that waits on
  a FIFO between the renames, so nothing sleeps); with the tool process killed while the script is paused it still
  declines, and the script finishes with one correct item; with the whole process tree killed it puts the backup back;
  a swap and an undo run under different `TZ` still match; two recoveries started together leave one usable item.
- `tools/installer/protocol_check.py` drives the real Framework on each system:
  - macOS: an interrupted update rolls back through the same run's undo and leaves the old tool's checksum; after the
    update driven by the released control script and after the second update, no `.old`, `.old-token`,
    `maintenance-update/` or `maintenancetool/` is left, though the fixture planted a `.DS_Store` in both.
  - Windows: the failing operation runs in the installation folder after step 4 and writes the hash of the checked
    copy the Framework is to read, which must be the 26.18 tool's, and the folder's listing; after the rollback none
    of the handoff's files is left (step 6). Each successful installation and update passes step 4 against the digest
    packaging wrote in, which `check_packaging.py` checks is written, and the Framework writes the tool from the checked
    copy; afterwards an installation leaves no handoff file, an update only its recovery copy of `<D>`, and the record
    names `<D>`. The app's tests `windowsToolGoesBackInPlaceAfterAStoppedRename` and
    `windowsToolIsReplacedWhenTheFirstRenameFailed` cover the recovery decision by the record, the recovery copy, step
    5c's detection and the opening rule, with the renames made in the test itself; on Windows the helper makes them. Before the first update the check plants the
    empty `maintenancetool\` an earlier update left; after each successful update, once the tool has been replaced with
    the app never started, it is gone. The app's test shows the app leaves it alone.
  - Linux: a failed update leaves `installer-runtime/` intact, its `dependencies.json` matching the libraries, the
    tool still answers an update check, and the purge removes the runtime and the lock file. The old exception that
    let a rolled-back Linux tool fail to start is gone.
- The app's recovery and cleanup are tested against a held lock in the app's Qt tests.

## Consequences

- Every installation carries `.MaintenanceTool.lock` until it is purged.
- The scripts depend on `/usr/bin/lockf` on macOS and util-linux `flock` on Linux, both part of the base system.
- The Linux tool's component is offered whenever the runtime's bytes change (ADR-0106, decision 4). That costs one
  swap and keeps the old runtime until the update succeeds.
- An old tool binary with a new runtime cannot follow a rollback, since the rollback puts the old runtime back.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Decide whether an update is running from the process named in the mark (ADR-0106) | Rejected: a force-quit tool, a time zone change or a second app each led it to take the backup at the wrong moment. |
| `QLockFile` in the app | Rejected: it is a process-number file, with the same stale-number problem the kernel lock removes. |
| A mark that older apps can read (process number only) with the run in a second file | Rejected: a second mark file kept forever for an exposure of milliseconds in one update. |
| Keep the Linux runtime in the app component and copy it aside before every update | Rejected: the runtime belongs to the tool, not the app; the copy covers only the one update that moves it (decision 8). |
| Remove the staging folder only when it is empty | Rejected: Finder writes files into it, and whatever is left once the staged item has moved out is debris. |
| Keep the staged Windows tool after an update | Rejected: the owner asked for no staging folder after a successful update, whichever tool drove it. |
