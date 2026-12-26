# Archives with a linked powder pattern

Each file was written through desktop Save a copy with Keep linked, using the
line-segment project and a separate `measured.dat` file:

```text
40 17.5 0.7
44 9.2 1.3
48 4.5 2.25
```

The 26.19 files came from the published Linux app. The 26.20 files came from
CI build `83e1031f2`, whose source tree matches the `v26.20` tag
(`04cf272e528dfcbf54adf9d7097841f9f6a1cc2d`). Both writers saved the archives
beside the original project. The test opens each fixture after moving the
archive away from the raw data, then selects the authored data with Locate.

## Archive with a linked scan

`26.20-scan.zip` was written with the same 26.20 Linux desktop runner.
Copy the `excluded_display/cw-scan` fixture to `original`, move its
`experiments/scan` directory to the sibling `links` folder, and change
`_sequential_fit.data_dir` to `../links` before opening the project.
Choose **Save a copy**, **ZIP**, and **Keep linked**, and save beside
`original`. The unmarked archive records `../../links`. The gate moves
it beside folders containing the same two file names and row counts,
with different intensities, then uses Locate to restore the authored scan.
