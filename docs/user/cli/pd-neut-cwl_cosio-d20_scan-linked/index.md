---
title: "Sequential magnetic fit: Co₂SiO₄, D20 scan linked from the data collection"
description: >-
  The 213-pattern D20 scan of Co2SiO4 with its files linked to the data collection instead of copied into the project:
  the files are downloaded once into the data cache and checked before the fit.
---

# Sequential magnetic fit: Co₂SiO₄, D20 scan linked from the data collection

The same fit as the [213-file scan](../pd-neut-cwl_cosio-d20_scan-213f/index.md), but the project holds no scan files.
The experiment saves where its files come from instead: the data collection entry
`pd-neut-cwl_cosio-d20_scan-213f-scan-files`, the number of files and one digest of the whole file list
([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)).

```text
_data_source.file_name 01_213_002p3440.dat
_data_source.collection_id pd-neut-cwl_cosio-d20_scan-213f-scan-files
_data_source.digest 84254be2c56d9f72b03ae9c531f9939616d963577cb2a2724a6d1a6c0b520b06
_data_source.bytes 12926118
_data_source.file_count 213
```

Before the first fit edi downloads the 213 files into the data cache it shares between the app, the command line and
Python, checks each file against the collection's digest and the list against the project's, and then fits from the
cache. Later fits read the cache without downloading anything. `analysis.edi` still names `experiments/d20_scan` and
`*.dat`: the pattern selects the files of the downloaded list.

## Running it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_cosio-d20_scan-linked/project --dry`. Set
  `EDI_COLLECTION` to read another copy of the collection, for example a local folder.
- **Python:** `edi.Project.load(...)` and `Analysis.fit()` read the links the same way.

The first run needs the network; without it the fit stops and names the files it could not read.
