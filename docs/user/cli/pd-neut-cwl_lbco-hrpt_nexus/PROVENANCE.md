# pd-neut-cwl_lbco-hrpt_nexus: provenance

## Sources

- **Data:** the HRPT (PSI) pattern of [`pd-neut-cwl_lbco-hrpt`](../pd-neut-cwl_lbco-hrpt/PROVENANCE.md), held in
  `project/data/hrpt.nxs` instead of the experiment. The file was written by h5py 3.12 (HDF5 1.14.4), not by edi, with
  `tools/cli_projects/build_nexus_example.py` from `data/pd-neut-cwl_lbco-hrpt-hrpt.xye` of EasyDiffraction's data
  collection at commit `6a93c460` (SHA-256 `83c7f3d2…be24`, 45 384 bytes). Its 3098 points are, number for number,
  the `_data` loop of `pd-neut-cwl_lbco-hrpt`.
- **Model:** `pd-neut-cwl_lbco-hrpt`'s structure, experiment and analysis unchanged, except that the experiment holds
  no measured data and links the file.

## Expected values

The references and regression pins are `pd-neut-cwl_lbco-hrpt`'s. The edi command line at the commit `expected.json`
names fitted this project and `pd-neut-cwl_lbco-hrpt` on the same build: the two machine records are equal in every
field but the elapsed time (reduced χ² 1.296848585, Rwp 0.07229128508, 4 iterations). That equality is the check that
a pattern read from a NeXus file fits exactly as a held one.
