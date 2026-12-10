# Rietveld fit: La₀.₅Ba₀.₅CoO₃, project kept as one NeXus file

The same fit as [La₀.₅Ba₀.₅CoO₃ on HRPT](../pd-neut-cwl_lbco-hrpt/index.md), with the whole project kept in one NeXus
(HDF5) file, `project.h5`, instead of a folder ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)). The
file holds the project folder's files unchanged in `/entry/edi_project`, and beside them the experiment's measured
and calculated patterns as NeXus data that other programs can plot.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_lbco-hrpt_h5/project.h5 --output DIRECTORY` writes the
  fitted project to a folder and leaves the file as it was; `--dry` fits without writing anything. Without either,
  `python -m edi fit` saves a successful fit back into `project.h5`.
- **App:** **Load project › Open project zip…** opens it. **Save project as › As NeXus file…** saves any project this
  way.
- **Python:**

  ```python
  import easydiffraction as edi

  project = edi.Project.load('docs/user/cli/pd-neut-cwl_lbco-hrpt_h5/project.h5')
  project.analysis.fit()
  project.display.fit.results()
  project.save_as('lbco.h5')  # a name ending in .h5 writes a NeXus file, .zip a project zip
  ```

The lesson [3.13. Save a project as a NeXus file](../../lessons/index.md) walks through it.

## What is checked

`expected.json` holds the references and pins of `pd-neut-cwl_lbco-hrpt` (`PROVENANCE.md` says why they carry over).
