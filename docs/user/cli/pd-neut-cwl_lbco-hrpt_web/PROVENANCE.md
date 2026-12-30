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

**Re-pinned 2026-12-30.** The pinned crysta program at `2f5fbbb268c5b8c107dd03dd9259ade3d348b6dd` fitted the
project with its locally staged measurement at SHA-256 `83c7f3d27d2e254367dd7dc3730261b9a5ebb811baaeed01fde050a7ba99be24`.
The fixture's remote link verified the same measurement in the edi replay.
Both took seven iterations. The reference quantities and comparison bounds still apply.
Raw crysta record SHA-256 `0b2ead816ce7af18b75c77ab40eaad8a5dbe253980ae1c111b5261bd9e2dc328`.
