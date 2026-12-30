# Copy or link online data

Measured data loaded from the web, from a data collection or from a web address, can be **copied** into the project
or **linked**. A copied file is part of the project: the project opens anywhere, with no network. A linked file stays
where it came from: the project saves only where it is, its size and its SHA-256 checksum, so it stays small, and edi
downloads the file again when it needs it, checking it against the checksum
([ADR-0130](../../dev/adrs/0130-copy-or-link-online-data.md)). In the desktop app a single measured-data file from
your computer can be linked too, by its location rather than a download: see [Link a local file](#link-a-local-file).

## Load from a web address

Open the Structure or Experiment page's load menu, or the **Datasets** cell's menu for measured data, and choose
**From web address…**. Paste the address of:

- a file, for example `https://example.org/data/pattern.xye`;
- a file on GitHub, `https://github.com/<owner>/<repo>/blob/<branch>/<path>`: it is read from
  `raw.githubusercontent.com`, and the branch is resolved to its commit, so the saved address keeps naming the same
  file when the branch moves on;
- a folder on GitHub, `https://github.com/<owner>/<repo>/tree/<branch>/<path>`: the files of that folder;
- any other folder whose address returns a plain file listing, such as a web server's directory page: the files of
  that folder.

Files of a folder load when their names hold only letters without accents, digits, `.`, `_` and `-`. The others, such
as `scan 030K.xye`, are left out and named in **Messages**; rename them on the server to load them.
**Load N datasets as** also says how many files of the folder were left out.

Press **OK**. If nothing is found, the reason stands under the address, which you can correct. A folder of measured data
asks how to load its files in **Load N datasets as**, and a file of many patterns asks in **Load N patterns as**. A
folder that serves an edi `index.json` is a collection: add it to the online sources in **Preferences** and search it
with **From EasyDiffraction database…** (for structures and experiments, **From online database…**). Structures, experiments and projects loaded from a web address are always copied; only
measured data can be linked.

## Copy data into the project

The choice is the box **Copy data into the project**. It is asked once, and where depends on how the data is loaded:

| Data loaded | Where the box is | Ticked at first |
|---|---|---|
| **From web address…**, whatever it is: a file, a folder or a NeXus series | Under the address; the windows after it do not ask again | Always: the number of files and their size are not known yet |
| One file from your computer or the collection | The last row of **Load measured data** | Up to 50 MiB |
| Several files from your computer, a collection entry of several files, or several chosen rows | **Load N datasets as** | Up to 20 files and 50 MiB |
| A NeXus file of many patterns (a series) from your computer or the collection | **Load N patterns as** | Up to 50 MiB |
| **From a folder on this computer…** | The last row of **Load measured data** | Up to 20 files and 50 MiB |

One GSAS file, a GSAS folder and a file that gives several datasets (several detector banks, for example) are always
copied, and the box is not shown for them; for several GSAS files, **Load N datasets as** shows it ticked and disabled,
with the reason.

A linked NeXus series stays one file, and the project reads its patterns from there. If a file from
a web address turns out to give several datasets, the window comes back with the address and says so. Where the files in
**Load N datasets as** cannot be linked, the box stays ticked and the line under it says why.

Untick the box to link the data: the experiment shows it as usual in this session, and the saved project keeps only the
link, written in the experiment's `_data_source` category:

```text
_data_source.file_name pattern.xye
_data_source.url https://raw.githubusercontent.com/<owner>/<repo>/<commit>/<path>/pattern.xye
_data_source.digest <sha256>
_data_source.bytes 45384
```

A collection entry is saved by its id instead of an address (`_data_source.collection_id`).

## Link a local file

In the desktop app, the same box appears when you load one measured-data file from your computer. Untick it and the
experiment reads the file where it is: the saved project keeps the file's location (`_data_source.path`) instead of
its data, with no checksum and no download. Opening the project reads the file from that location, with no data
cache and no network; if the file is not there, the project still opens, without that experiment's data. The Experiment
page then says **Data not found**: choose **Locate file…**, or **Locate folder…** for a scan
that reads a folder.

In the web app a file chosen from your computer is kept only in the page while it is open, so it is always
copied into the project and the box is not shown. Link only data from the collection or a web address there. Choosing to link also keeps linked data linked when
this project is saved in the current session, unless **Data on save** on the Project page already
says otherwise.

Python opens and fits a project with such a link and reads the file at its saved location. It has no command of its
own that writes a link: load the file in the app, or copy the data, as `ExperimentFactory.from_data_path` does.

## Open a project with linked online data

This section is about data linked from the collection or a web address; a [linked local file](#link-a-local-file) is
read from its location when the project opens. Opening a project reads neither the network nor the data cache for
online links: the Experiment page says the data is not loaded yet.
Press **Download**, or start a fit, which reads it first: from the data cache when it holds the file, with no network,
else from where the link says. A file whose checksum differs from the saved one is refused, and a linked scan's files
are checked again before every fit. Offline, only data the cache already holds can be fitted.

Python, `python -m edi` and the standalone `edi fit` read linked data the same way, from the same cache:

```bash
python -m edi fit docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project --dry
edi fit docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project --dry
```

```python
import easydiffraction as edi

project = edi.Project.load('docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project')
project.analysis.fit()  # downloads the pattern once, then fits
```

## Scans linked from a collection

A collection can publish a scan as one entry of its files, in name order. A project that links such an entry saves the
entry's id, the number of files and one checksum of the whole file list (`_data_source.file_count`); its
`_sequential_fit` declaration names the files as for a scan in a folder. Before the first fit edi downloads the files
into the cache, checks each one and the list, and fits from there. The example
[LATP on BM01](../cli/pd-xray-cwl_latp-bm01_scan/index.md) links its 73 patterns that way.

The app links such an entry when it loads it. Search the collection, load the entry's row, and in **Load N datasets
as** choose **One experiment, the files as a scan** and clear **Copy data into the project**. The files go
into the data cache, and the template experiment saves the link. A folder's row from a web address links the same
way, by the folder's address (`_data_source.url`): edi lists the folder again when it needs the files, and checks them
against the saved file list. Files from several entries or web addresses are always copied for a scan.

Loaded as one experiment per file, the files of an entry can be linked too. Each experiment then saves the
entry's id, its file's name and that file's checksum, and edi downloads that file again when it needs it.

Select the row of such an entry on its own. Several selected rows load every file of each, so two entries of several
files can make one series of joint fits; an entry of several files selected together with single files is refused
before anything is downloaded.

## The data cache

Linked files are kept in one data cache for the app, the command line and Python, one folder per checksum. In the app,
**Clear data cache** in **Preferences** shows its size and empties it; linked data is then
downloaded again when needed. The cache is held to 5 GB: past that, the entries used least recently go first, never
those of the project being read. The environment variable `EDI_CACHE_DIR` moves the cache to another folder, and
`EDI_COLLECTION` makes the command line and Python read another copy of the collection, for example a local folder.

In the web app the cache is kept in the browser's own storage for the site, shared by its tabs, so a project opened
again after a reload or on another day reads its data from there, checked again, without downloading it. A file is
brought back into the page only when it fits the web app's 50 MB limit for files read whole. A larger linked series is
read in blocks when its host answers range requests and the file has a checked block table; otherwise the web app
refuses it, while the desktop app, Python and both command lines download it whole once. **Clear data cache** clears it too, except what a project open in another tab is
using. When the browser's storage is full, a download stays in that tab only and the app says it will be downloaded
again next time. A browser without that storage keeps the cache for the tab's session only.
