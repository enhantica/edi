# pd-neut-cwl_lbco-hrpt_h5: provenance

## Sources

- **Project:** [`pd-neut-cwl_lbco-hrpt`](../pd-neut-cwl_lbco-hrpt/PROVENANCE.md)'s folder, with only its name and
  description changed, saved by edi's Python `Project.save_as('project.h5')` as one NeXus file. h5py 3.12 reads the
  file back as `/entry` (`NXentry`), the four project files byte for byte in `/entry/edi_project` (`NXcollection`), and
  `/entry/hrpt` (`NXdata`): `two_theta` in degrees, `intensity_meas` with `intensity_meas_errors`, and
  `intensity_calc`, 3098 points each.
- **Data and model:** `pd-neut-cwl_lbco-hrpt`'s, unchanged.

## Expected values

The references and regression pins are `pd-neut-cwl_lbco-hrpt`'s. The edi command line at the commit `expected.json`
names fitted `project.h5` and `pd-neut-cwl_lbco-hrpt` on the same build: the two machine records are equal in every
field but the elapsed time (reduced χ² 1.296848585, Rwp 0.07229128508, 4 iterations). That equality is the check that
a project kept as one NeXus file fits exactly as its folder does.
