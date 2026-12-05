# pd-neut-cwl_lbco-hrpt_web: provenance

## Sources

- **Data:** the HRPT (PSI) pattern of [`pd-neut-cwl_lbco-hrpt`](../pd-neut-cwl_lbco-hrpt/PROVENANCE.md), not held in
  the project. The experiment links the file `data/pd-neut-cwl_lbco-hrpt-hrpt.xye` of EasyDiffraction's data
  collection by its web address on `raw.githubusercontent.com`, pinned to the collection's commit `6a93c460`, with the
  file's SHA-256 (`83c7f3d2…be24`) and size (45 384 bytes) ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)).
  Its 3098 points are, number for number, the `_data` loop of `pd-neut-cwl_lbco-hrpt`.
- **Model:** `pd-neut-cwl_lbco-hrpt`'s structure, experiment and analysis unchanged, except that the experiment holds
  no measured data.

## Expected values

The references and regression pins are `pd-neut-cwl_lbco-hrpt`'s. The edi command line at the commit `expected.json`
names, built against crysta 30be5d973, fitted this project twice, downloading the file and then from the data cache,
and fitted `pd-neut-cwl_lbco-hrpt` on the same build: the three machine records are equal in every field but the
elapsed time (reduced χ² 1.296848585, Rwp 0.07229128508, 4 iterations). That equality is the check that a web-linked
pattern fits exactly as a held one.
