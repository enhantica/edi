# 0130. Copy or link online data

- **Status:** Accepted
- **Date:** 2026-12-05
- **Implementation:** 🟡 Partially implemented — the link record, the file-list digest, the block table, the shared
  cache and its Preferences row, From web address…, scans published as one entry of files, the new
  `_data_source` tags with the meaning table's refusals, linked collection scans (`prepare_scan`,
  `scan_runtime_config`, the template checked by source), web-address links of one file and the storage row in the
  load popup are in place, and the app reads a linked collection scan from the cache at open or downloads it with
  Download or a fit, and links a whole collection entry of several files as a scan when it is loaded, or its files
  one by one as separate experiments, and the core reads one powder pattern from a NeXus file (the generic
  part: entry, `NXdata`, `signal`, `axes`, errors, units, bin edges) with every libhdf5 call on one worker thread,
  and a local NeXus series (`path` + `member`, a 2-D signal) loads as one experiment whose scan reads the rows in place
  through crysta's `ScanPoints` on the project, keyed by zero-padded index; a series linked from the collection or a web address is read from its whole file,
  fetched once into the data cache and checked against `digest` (`Project::linked_series_file`, never saved), as every link
  without `blocks_digest` is read; web-address scans, piecewise block reads and `.h5` saving are in place; the table of
  facility layouts (point 8) is not built
- **Priority:** High
- **Forward constraint (binding on new features):** data a project reads from the web is linked by one source and one
  content identity on `_data_source`, and no byte of it reaches a reader, a fit or a save before it passes its check
  against that identity; every interface reads it through `edi::online` and the one shared cache, supplying only its
  transport.

**Amended:** [ADR-0131](0131-one-hdf5-build-for-every-platform.md) replaces the library source: HDF5, HighFive and zlib
are built from one pinned source by edi's CMake on every platform, the web build included, not taken from conda-forge.

## Context

ADR-0068 lets a user load structures, experiments and measured data from online collections, and ADR-0069 lets a
project link a measured data file, by path or by collection entry and digest, instead of holding it. ADR-0088 extends
that to series. Three things were missing: a project could not link data from an arbitrary web address, a recorded
scan of many files could not be linked at all (the collection published it as one zip), and large files, such as one
HDF5 file holding tens of thousands of patterns, could only be read whole. The owner asked that online data can be
copied into the project or kept linked, with the existing storage choice, and that large files are read only where
they are needed.

## Decision

1. **One storage choice.** Linking stays ADR-0069's "Copy data into the project" check box, with its wording, its
   preset (on for at most 20 files and 50 MiB, off above) and its tool tips. A load of one measured data file shows it
   as the last row of ADR-0126's popup; a load of several keeps it in Load N datasets as. **From a folder on this
   computer…** asks in the popup too: ticked, every file is copied into the project, whatever the number and size.
   Structures, experiments and projects from the web are always copied.
   The route decides where it is asked: for a web address, in the From web address… window, for every kind of data
   there, a NeXus series included, where the box starts ticked because the number of files and their size are not known
   before the download; for files of the computer or of a collection, in the load popup for one file, in Load N datasets
   as for several and in Load N patterns as for a NeXus series. One GSAS file, a GSAS
   folder and a file that gives several datasets are always copied, and the box is not shown for them; for several GSAS
   files, Load N datasets as shows it ticked and disabled, with the reason.
   A scan links a collection entry whole. Loaded as separate experiments, a file of such an entry is linked by the
   entry's id, the file's name and its own digest, whether one entry or several were chosen. Several chosen rows of a
   collection load every file of each; an entry of several files chosen together with single files is refused before
   the download. A downloaded file whose size or digest is not the one of the listing is read again with a
   new listing, whose digest is the one saved; the files of one load must all agree with that listing, else the load is
   refused. A download that fails, as for a file now larger than the listing says, is refused without reading again.
   It is asked once: what From web address… or Load N datasets as was answered is not asked again by a later window of
   the same load. Files picked in a browser are gone with its tab, so they are always copied and the box is not shown.

   A NeXus file whose x is Q or d is linked only when it has its own wavelength or d-to-TOF calibration
   (2026-12-10). Otherwise x would come from the experiment's, which a fit changes, and the data would move when the
   project is opened again. Such a file is refused (`edi::moving_axis_refusal`) with Copy data into the project as the
   remedy. Its series is refused copied too, since a copied series is still read from its file: the calibration has to
   be in the file, or one pattern is copied as data. A project saved with such a link opens without those data, says
   why, and keeps the link; its other links are read, from this computer or online (`edi::linked_data_refusal`).

   A scan of separate files reads text files. One made of NeXus or HDF5 files is refused before the project takes it
   (`edi::check_new_scan_files`, which every load passes with every file of the scan, 2026-12-10): the files are loaded as
   separate experiments, or their patterns put in one file as a series.

2. **A link names one source and one content identity** (`edi::online::DataLink`, `core/include/edi/online_link.hpp`):
   - the source is `_data_source.url` or `_data_source.collection_id`, never both;
   - `digest` is the lowercase SHA-256 of the file, or of the file list for a source of several files, and `bytes` the
     total size. Both one-shot and streamed digests use crysta's SHA-256 implementation.
   - `blocks_digest` binds a block table (point 5) and is present only when the link may be read in pieces;
   - `blocks` is that table itself, as a text field, saved beside its digest (point 5);
   - `member` names a dataset inside an HDF5 file;
   - `file_count` is the number of files of a source of several files.

   These tags join the existing `_data_source` record. crysta writes that record, so its category carries them too.

3. **A source of several files** (a collection entry of several files, a GitHub folder, a folder URL) is linked by one
   digest: the SHA-256 of `<name>\t<sha256>\n` per file, names in bytewise ascending order, the order crysta's folder
   scan sorts them in. An index entry of several files must list them in that order, in one folder, with unique names
   and a digest each; the index reader and `tools/data/build_collection.py check` refuse one that does not. The
   collection publishes each recorded scan as such an entry beside its zip. A linked scan saves `_sequential_fit` as
   before, with `data_dir scans/<name>`, the folder a copy would use. A series of several detector banks has one link
   for the files of all its banks, saved by one bank's experiment; the patterns in `_sequential_fit_experiment` give
   each bank its files, and that experiment's `file_name` is its file of the template point (2026-12-11). At use, `edi::online::prepare_files` makes the
   cache entry hold exactly the verified members and the scan runs with a runtime copy of the configuration whose
   `data_dir` is that cache folder; the saved project never holds a cache path.

4. **Web addresses.** `edi::online::Resolve` (`core/include/edi/online_location.hpp`) turns a typed address into a file
   or a folder's files. A GitHub `blob` address is read from `raw.githubusercontent.com`, a `tree` address is listed
   through the contents API, and a branch or tag is resolved to its commit, so a saved link never follows a moving
   ref. Any other folder is read through its edi `index.json`, else its HTTP directory listing, files of that folder
   only. From web address… is its window (ADR-0068). A linked scan read again from a folder takes the files its load took:
   the folder's measurements, or with an index the entry whose file list has the saved digest.

5. **Large files are read in verified blocks.** A file is read through 4 MiB blocks. Its block table is a small text
   file: `edi-blocks/1`, then `<bytes> <sha256> <block size>`, then one SHA-256 per block. The table is bound to the
   link by `blocks_digest` and its header must equal the link's `bytes` and `digest`; a table that fails is never
   used, and the file is then read whole and checked against `digest`. A host that does not answer a range request
   with `206` and the range asked serves no ranges. A direct URL without a manifest is enrolled by one full download,
   hashed as it arrives, which also writes its table.

   The table travels with the project (amended 2026-12-08): the link saves it as `_data_source.blocks`, so a machine
   that never downloaded the file reads it in blocks too. A read takes the project's table first, then the cache's,
   then `<address>.blocks` from the host, and uses each only when it hashes to `blocks_digest` and its header matches
   the link. It costs about 65 bytes of the experiment file per 4 MiB block, some 16 KB per GB. The table is kept in
   the experiment file rather than as a separate project file because that file already goes through every save,
   Save as, `.zip`, `.h5` and browser path; a separate file would need copying in each of them. A link enrolled before
   this amendment carries no table until a load enrols it again; until then it reads as before.

   A file read whole, a web address without a usable table or a host that stops serving ranges at any block, is written
   to a staging file in the cache as it arrives, never more than the link's `bytes`, and published only once its digest
   matches (amended 2026-12-08). The desktop app, the command line and Python stream it; the browser reads it in memory,
   within its full-read bound.

   Every body is bounded while it arrives, never after (amended 2026-12-08): a linked file or a collection member by
   the size its link or file list records, a block table by the size a table for that file can have, an index or a
   folder listing by 64 MiB, and a link saved without a size by 2 GiB. An error page is kept to its first 64 KiB, and a
   range answer to the bytes asked and one more. In the browser no read passes its full-read bound (edi ADR-0110), and
   the app reads through the browser's own fetch as a stream, cancelled as soon as a body passes its bound: Qt's
   WebAssembly reply holds a whole body before the app sees any of it. A range request answered with anything but 206
   is not read at all. A collection file is asked for by its own name and, for a series with a block table, read by range from the address
   the collection gives it; that address is looked up only when a block or the table must come from the host, so a
   series whose table and read blocks are kept reads offline.

   What reads linked data reads a private view of what was checked, never the shared cache entry (amended
   2026-12-08): a read-only copy, checked as it is made, of a linked folder's members (exactly those its checked list
   names) or of a series read whole. A cache entry later changed in place, replaced or removed cannot reach a reader.
   Views are under `views/` in the cache, one per digest, shared by every process (amended 2026-12-13), so a scan's
   results name the same files in the next session; each process using a view holds a lock on it, and a view goes
   when no process holds it: at the end of the last process using it, or when eviction or Clear find its digest kept
   by nothing. They count toward the cache's size.

6. **One cache for every interface.** The cache root is the folder the app's `QStandardPaths::CacheLocation` names,
   or `EDI_CACHE_DIR`; the command line and Python use the same folder. An entry is `data/<digest>/`, published only
   after its check, by rename, and checked again on every read: a file that no longer matches is deleted and fetched
   again. The cache keeps at most 5 GB, evicting the least recently used entries but never those the open project
   links; Preferences shows its size and clears it. The app's older `collection/<sha256>-<name>` files are adopted
   when they still match.

7. **What a template's `_data_source` means is decided by its tags alone**, with no network and no cache:

   | template `_data_source` | meaning |
   |---|---|
   | none, `path`, or `collection_id`/`url` without `file_count` above 1 and without `member` | a link of one experiment, as before |
   | `collection_id`/`url` with `file_count` above 1 | a linked scan of several files (point 3) |
   | `collection_id`/`url` with `member` | a linked HDF5 series |
   | `path` with `member` | a local or embedded HDF5 series |
   | `file_count` above 1 with `member`, or `member` without `_sequential_fit` | refused, naming the tags |

   Existing projects open and save unchanged. A saved scan template is checked by its source: a folder scan as before;
   a linked scan by its spelling and pattern at open and readback, and by membership only when its data is used; an
   HDF5 series by its point key's digits at open, and by range and width at the first listing of its points. A project
   whose linked data is not cached opens offline and shows "Data not found" with Download.

8. **NeXus and `.h5`.** edi's core reads NeXus files with a table of facility layouts that presets ADR-0126's
   essential values; a `.h5` project holds the project's files as an `NXcollection` named `edi_project` beside a thin
   NeXus layer, and opens as a `.zip` project does (ADR-0052). Save as embeds linked data per link kind through
   ADR-0088's "Measured data" row.

9. **One path to linked data.** `edi::online::prepare_linked_data` (`core/include/edi/linked_data.hpp`) is the only
   code that serves a series in blocks, prepares a linked scan's folder or writes the cache. Each interface brings
   only its bytes: a `CollectionReader` for collection entries (the app's also reads its bundled examples), a
   transport for web addresses and one for ranges. Every fit start, view, Download and copy calls it, in the app as
   on the command line and in Python, whether or not the project already holds its data:
   - a cached file, a folder's member list or a series is checked again on each call, and anything changed is
     fetched again before a reader sees it;
   - every later read of a downloaded folder member, by any view, Follow, report or fit, checks the member against
     the folder's verified list (`<entry>.files`) first, and refuses a member changed before or during the read;
   - a single pattern already in memory keeps it when its copy has gone, since nothing reads that file again;
   - a series read in blocks is served while the caller holds the handle `serve_blocks` returns, and a sparse copy
     nothing serves is never opened as an ordinary file;
   - each such registration has an id the project keeps beside the file's path, and every read of the series for
     that project (open, missing block, fetch and retry, on any thread) keeps to it: another project serving the
     same cache path never answers it, and a read whose registration has gone refuses;
   - Download completes the series through `complete_served_series`, the same blocks and checks, and the project then
     reads the whole file: its scan datasets are listed again from it, since the sparse copy is no longer served.

   The app runs it off the GUI thread on a copy of the project and applies the result. The single-thread web build
   runs it on the page's thread, where a read that has not arrived ends the run, which starts again once it has.
   An open project holds its cache entries (`hold_cache_entries`), so upkeep and Clear keep them. Load routes keep
   what they fetched through `keep_fetched_file`, `keep_fetched_series` and `keep_fetched_files`, the same checks.
   `tools/checks/linked_data_owner.py` refuses any use of the serving, scan or cache functions, a call or a
   reference, outside the files of the path, and any of them a path file is not listed for.

10. **The browser keeps its cache between page loads** (amended 2026-12-08; `app/src/web_data_cache.cpp`). The web
    app's core cache lives in the page's memory file system, as in point 6. After a preparation or a Download, each
    entry the project links is copied whole into the origin private file system, checked first against its link: a
    file hashing to the link's digest with its block table hashing to the table's, or a folder's list hashing to the
    digest with every member it names; a sparse copy or a folder without its list never. Before the next preparation, the entries the project links
    come back the same way and the core checks them as it checks any cached file.
    - **Visibility is a record.** An entry is visible only through its IndexedDB record (`edi-cache`, store
      `entries`): its folder, its files' names, sizes and SHA-256, the generation it was written under and when it was
      last used. A writer stages the files in a folder named after its tab lock, then writes the record under the
      exclusive `edi-cache` Web Lock, only if the generation is still the one it staged under and the record is still
      the one it saw (a whole file may replace a table only). The transaction's completion is the commit: before it,
      the old record stands and the stage is removed; after it, the entry is published. A folder no record names any
      more (replaced, cleared, evicted or damaged) is marked in the transaction that stops naming it, and the mark
      goes only once the folder is removed, so a removal that fails is retried at every sweep. Files are compared by
      name, size and SHA-256, so a link naming another block table for the same bytes is another entry; a table under
      the name that is not the one the link names, then or by the time it is copied, is left out, and the verified
      file is kept without it. Each file, list and table is read only at the size it was admitted with. An entry a
      reload could not bring back within the full-read bound is not kept, and the app says so.
    - **Liveness is a Web Lock.** Each page holds `edi-tab:<tab>.<epoch>` while it lives and records its holds (store
      `holds`) under it. A record counts while its lock is held; when the browser cannot list locks, every record
      counts and nothing is evicted. A page acts in an epoch only once it holds that epoch's lock and has written its
      holds as they are when that write ends (they are rewritten while they change under it); a page back from the
      back/forward cache starts a new epoch, letting older locks go only after a newer epoch's holds are written, and
      every change checks the epoch in its own transaction, after its reads and right before its writes. A page that cannot take its lock, open the database or write its
      holds keeps its cache in memory, lets its lock go (and any lock granted later), and every call waiting on it
      answers so. Closing a project
      writes the tab's new holds at once.
    - **Restore reserves before it reads.** Under the shared lock a restore reads one record, reserves its exact size
      plus its largest file once more (the bytes in flight) against the tab's full-read bound (edi ADR-0110, less
      what the tab has restored and is still in its memory cache), proves each file's size before reading it and its
      SHA-256 before writing it, then installs the files still absent, a folder's list last; a step that fails takes
      back exactly the files it installed. Restores of one digest run one after another, and each file is charged
      once, while it is in the memory cache; charges of files that left it are given back before each restore
      decides what is absent. A link gets a kept block table only if it is the one the link names. An
      entry that does not fit is not restored; a file that does not match is refused, its record and folder removed,
      and it is fetched again. A second restore of the same digest waits for the first and adds only its own names; a
      name the memory cache lacks gets its own copy, reserved too, since the core reads one regular file per name.
    - **Clear and eviction** run under the exclusive lock. Clear raises the generation in the same transaction that
      removes every record no live tab holds, then sweeps stages whose writer's lock is free. Eviction keeps the
      records under the smaller of 5 GB and the browser's quota, least recently used first, never a held one.
    - **When storage is short** an entry stays in the tab's memory for the session and the app says so; nothing
      partial stays. A browser without the origin private file system, IndexedDB or Web Locks keeps the cache per tab
      and in memory, as before.

## Consequences

- A project can stay small while its data lives on the web, and still opens offline once its data is cached.
- A project carries its series' block tables, so it reads them by range on any machine; its experiment file grows by
  about 16 KB per GB of linked series.
- Every byte read through a link is checked against what the project saved, so a changed source or a damaged cache is
  reported, never fitted.
- The command line and Python read linked collection data themselves; before, only the app could.
- crysta's `_data_source` category gains the new tags, since crysta writes the project.
- A host's range support must be measured before relying on it; without ranges the desktop reads a file whole and the
  web app refuses files above its full-read bound.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| A second check box, "Keep online (link)" | Rejected: a second, inverted wording of ADR-0069's choice |
| A new `_scan_source` category for linked scans | Rejected: `_data_source` already names a link; one record keeps one meaning table |
| Unpacking a large HDF5 series into one file per pattern | Rejected by the owner: it multiplies the data and loses the file's own metadata |
| Trusting HTTP ranges without a block table | Rejected: a range answer cannot be checked against the file's digest until the whole file is read |
| A cache folder per interface | Rejected: the app, the command line and Python would download the same data three times |
