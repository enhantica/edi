# Rietveld fit: La₀.₅Ba₀.₅CoO₃, HRPT pattern read from a NeXus file

The same fit as [La₀.₅Ba₀.₅CoO₃ on HRPT](../pd-neut-cwl_lbco-hrpt/index.md), but the experiment holds no data. It links
a NeXus file in the project folder instead ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)):

```text
_data_source.file_name hrpt.nxs
_data_source.path data/hrpt.nxs
```

`data/hrpt.nxs` has one `NXentry` whose `NXdata` holds the pattern: `two_theta` in degrees as the axis, `intensity`
as the signal and `intensity_errors` beside it. The monochromator's wavelength, 1.494 Å, is in
`/entry/instrument/monochromator/wavelength`. edi reads the file as it reads facility NeXus files without a known
layout: the `signal` and `axes` attributes name the datasets, the axis `units` say it is 2θ.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project --dry`.
- **App:** open the project folder. To read a NeXus file of your own, choose it in Load measured data, as any other
  data file.
- **Python:**

  ```python
  import easydiffraction as edi

  project = edi.Project.load('docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project')
  project.analysis.fit()
  project.display.fit.results()
  ```

  A new experiment reads the same file, and takes its wavelength from it:

  ```python
  project.experiments.add_from_data_path(
      name='hrpt',
      data_path='hrpt.nxs',
      sample_form='powder',
      beam_mode='constant wavelength',
      radiation_probe='neutron',
      scattering_type='bragg',
  )
  ```

## What is checked

`expected.json` holds the references and pins of `pd-neut-cwl_lbco-hrpt` (`PROVENANCE.md` says why they carry over).
