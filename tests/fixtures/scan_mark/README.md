# Two-point CoSiO scan from EasyDiffraction 26.20

The input is the released `pd-neut-cwl_cosio-d20_scan-213f` example with
only its first two measured files. The published Linux x86-64 26.20 app
opened the folder and ran the scan through Analysis → Fit. It wrote
`analysis/results.csv` and `analysis/scan-run.json` in the open folder.
The app's receipt and the input files are kept as written. The structure
file has no OG number, OG name or magnetic point-group name. Edi fills them
when it opens the project.

The test copies the two measured files from the fixed copy of the same example
in `tests/fixtures/projects`. Their bytes match the files used by the released app.
