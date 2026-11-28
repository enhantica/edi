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
   delete it. So the staged tool never goes into the installation folder: the component's script hands it to the
   Framework through a folder of this run's own in the user's temporary folder, as decision 9 sets out.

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

9. **The Windows handoff, step by step.** One file is handed over: the signed tool. `<T>` is the tool's `%TEMP%`, or
   `%LOCALAPPDATA%\Temp` when that is empty; without either the run stops before it unpacks. `<H>` is
   `EasyDiffraction-MaintenanceTool-<milliseconds>-<random>`, a name the tool component's script makes once per run and
   keeps only in memory, so `<T>\<H>` belongs to this run alone. `<D>` is the signed tool's SHA-256, which packaging
   writes into that script. In `<T>\<H>` the unpacked file is `MaintenanceTool.update.exe` (A) and the file the
   Framework writes the installed tool from is `MaintenanceTool.verified.exe` (B), which exists only once it is proved
   to be the signed tool. Every command runs `cmd.exe` in `<T>` or `<T>\<H>` and names only `<H>` or these files, never
   a path; the installation folder never holds either file. The tool component sets the Framework's dialog for a failed
   unpack or operation (`installationErrorWithCancel`) to answer Cancel, so on Windows such a failure always rolls the
   run back: no Ignore lets a run go on without the signed tool, and no Retry is offered either.

   | Step | Who | What happens | Settled before it | When it fails |
   |---|---|---|---|---|
   | 1. A run starts, installation or update | script | Makes `<H>` and points `setInstallerBaseBinary` at B; nothing is on disk yet | — | — |
   | 2. `beginInstallation` | script | Removes the empty `EasyDiffraction-MaintenanceTool-*` folders in `<T>` whose name is more than a day older than this run's (`rmdir` without `/s`) | An empty folder holds nothing any run needs, and a run's folder is empty only between the Framework creating it and writing A, never for a day; a folder still holding a file is left, however old, as its run may still be open | Exit 0: nothing depends on it |
   | 3. Unpack | Framework | `Extract` creates `<T>\<H>` and writes A | — | Cancel: the run rolls back (step 6) |
   | 4. Check, an operation after the unpack | script | A's SHA-256 (`certutil -hashfile`) must be `<D>`; A is copied to `MaintenanceTool.verified.part`, whose SHA-256 must be `<D>` too, which is then renamed to B | The Framework reads only B, and B exists only after both checks | No B; the part goes; Cancel: the run rolls back. A rejected A, even one that cannot be deleted, is never read |
   | 5a. A successful installation | Framework | Writes `<target>\MaintenanceTool.exe` from B byte for byte (nothing is appended on Windows), and deletes B | Step 4 | The Framework logs a failed write and builds the tool from its own bytes, which are not the signed tool (5a′) |
   | 5a′. Its `installationFinished` | script | The installed tool's SHA-256 must be `<D>`; if it is not, IFW's Copy operation puts A, proved in step 4, over it and the check runs again; if it still is not, the user is told to install again. Then A goes | The installation's own folder; the installer holds the rights it ran with | The message; the tool still opens |
   | 5b. A successful update, `installationFinished` | script | Checks that B is `<D>`; then A goes. If B is missing or not `<D>`, it is never registered again: the script registers a new name, `MaintenanceTool.verified-2.exe`, unpacks `component.archives` into `<T>\<H>` again and runs step 4 into that name; if that copy is not made, tells the user the Maintenance Tool was not updated | The Framework reads the registered file only as it quits, after this | No file at the registered name: the Framework keeps the installed signed tool |
   | 5c. Final write, as the updating tool quits | Framework | Writes `MaintenanceTool.exe.new` from B, then deletes B | Steps 4 and 5b | The Framework logs it, deletes B and renames nothing: the installed signed tool stays and works. A B it cannot delete stays in `<T>` |
   | 5d. Final rename | Framework | Renames the running `MaintenanceTool.exe` to `MaintenanceTool.exe.tmp.<suffix>.<n>`, then `MaintenanceTool.exe.new` to `MaintenanceTool.exe`, and starts it to delete the first | Step 5c wrote `.new` whole | The Framework checks neither rename. With no `MaintenanceTool.exe`, the app at start and before Update or Maintenance renames `MaintenanceTool.exe.new` into place, or, without it, the newest `MaintenanceTool.exe.tmp.*`, the previous tool, back. It does so only while `MaintenanceTool.exe` is missing, which is the rename the Framework makes itself, so the two end the same whichever comes first. In a folder the user cannot write, such as Program Files, the start only tries; when the user opens Update or Maintenance the app asks Windows to run itself elevated with `--restore-maintenance-tool`, which makes the same rename and nothing else |
   | 6. A run that did not succeed, `installationFinished` | script | Removes `<T>\<H>` with `rmdir /s /q`, retrying for ten seconds while something holds a file, then checks it is gone | `<H>` is this run's: its name was made in step 1 | A folder still held is logged; step 2 of a run a day later removes it |
   | 7. Removal of the installation | Framework | Undoes the tool component's saved operations: the unpack's undo removes A if it is still there, the check has no undo, and B was the Framework's to delete in 5a or 5c | — | Nothing there to fail or ask |

   Steps 2 and 6 never touch a folder another run uses: step 6 removes only this run's, step 2 only empty folders a day
   old, so an installer left open on its last page, which writes its tool only when it closes, keeps its folder.
   The unpack's own undo cannot be relied on for the folder: a run can fail before any operation of the tool component
   was recorded, so step 6 is the script's, in `installationFinished`, which follows every rollback and cancel. A run
   whose process is killed may leave its folder in `<T>` with what it holds; no later run can tell it from an open one,
   so it is left to the system's cleanup of temporary files.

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
  - Windows: the failing operation runs after step 4 in the update's own folder in the temporary folder and writes that
    folder's name, never its path, and the staged tool's hash there, which must be the 26.18 tool's; the check joins the
    name to the tool's own temporary folder and requires that folder gone after the rollback (step 6) and no staged tool
    in the installation. Each successful installation and update passes step 4 against the digest packaging wrote in,
    which `check_packaging.py` checks is written, and the Framework writes the tool from the verified copy. The app's
    test `windowsToolGoesBackInPlaceAfterAStoppedRename` covers step 5d's recovery in a writable folder. Before the
    first update the check plants the empty `maintenancetool\` an earlier update left; after each successful update,
    once the tool has been replaced with the app never started, neither it nor the staged file is there. The app's test
    shows the app leaves both alone.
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
