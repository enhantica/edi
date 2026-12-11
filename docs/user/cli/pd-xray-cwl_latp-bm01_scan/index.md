---
title: "Sequential fit: LATP, BM01"
description: >-
  Fit three phases, LATP and two AlPO₄ forms, to 73 synchrotron X-ray patterns from BM01 at ESRF, one after another, with linked displacement parameters.
---

# Sequential fit: LATP, BM01

Fit three phases, LATP and two AlPO₄ forms, to 73 synchrotron X-ray patterns from BM01 at ESRF, one after another, with linked displacement parameters.

The app lists it as **LATP [R-3c] / AlPO₄ [C222₁] / AlPO₄ [P6₃mc] · BM01 @ ESRF**.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-xray-cwl_latp-bm01_scan/project --dry` (fits
  without writing back; drop `--dry` to save the result into the project).
- **App:** open it from the Examples on the Home page.
- **Python:** the tutorial [pd-xray-cwl_latp-bm01_scan](../../tutorials/pd-xray-cwl_latp-bm01_scan.ipynb) loads this project and works through it.

All three use the same project, in `docs/user/cli/pd-xray-cwl_latp-bm01_scan/project`.

## The linked scan

The project holds none of the 73 patterns. Its experiment saves where they come from: an entry of the data collection,
the number of files, their total size and one checksum of the file list
([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)).

```text
_data_source.file_name latp_312.dat
_data_source.collection_id pd-xray-cwl_latp-bm01_scan-scan-files
_data_source.digest 4d432bd065e2ce3bb3fff562137f341d5cdabd8a1d29976a44560d689413d648
_data_source.bytes 11312226
_data_source.file_count 73
```

edi downloads the files into the data cache that the app, the command line and Python share, and checks each one. The
app fetches a few at a time, as a view or a fit needs them; the other two fetch them all before the first fit. Later
fits read the cache. The first run needs the network.

## The start

The template pattern, latp_312, starts from an earlier fit of that pattern; each later pattern starts from the fit before it.

## Sources

Where the data and the model come from, with each data file's checksum and licence:
[`PROVENANCE.md`](https://github.com/enhantica/edi/blob/main/docs/user/cli/pd-xray-cwl_latp-bm01_scan/PROVENANCE.md).
