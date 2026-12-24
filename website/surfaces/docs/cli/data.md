---
icon: fa5/database
---

# Get data and tutorials

Both command lines list EasyDiffraction's collection and download from it, the same collection the
application's **Load ▾ From online database…** reads. The commands are the same with `edi` (the standalone
executable) and `python -m edi`.

=== "Standalone executable"

    ```console
    edi list-data
    edi list-data --kind project
    edi download-data pd-neut-cwl_lbco-hrpt -d data
    edi list-tutorials
    edi download-tutorial lesson-1.1 -d tutorials
    edi download-tutorial 1 --py
    edi download-all-tutorials -d tutorials
    ```

=== "Python package"

    ```console
    python -m edi list-data
    python -m edi list-data --kind project
    python -m edi download-data pd-neut-cwl_lbco-hrpt -d data
    python -m edi list-tutorials
    python -m edi download-tutorial lesson-1.1 -d tutorials
    python -m edi download-tutorial 1 --py
    python -m edi download-all-tutorials -d tutorials
    ```

A name is an entry's id or its number in the listing, which is the same with `--kind`; use the id in
scripts. A project archive is unpacked into its own folder, and the command prints where. Sizes and
SHA-256 digests are checked, and `-o`/`--overwrite` replaces what is already there. `--source` reads
another collection. Set `EDI_COLLECTION` to choose another data source.

`list-tutorials` lists the Python notebooks in [learning-path order](tutorials/lessons/index.md).
Tutorial IDs start with `lesson-`. Add `--py` to download a Python script.

The standalone executable uses the operating system's secure connections: built in on Windows and
macOS, and the libcurl library on Linux, which most systems have. Without it, the download commands
say so, and `--source` with a local folder still works.
