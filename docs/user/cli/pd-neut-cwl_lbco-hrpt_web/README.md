# Rietveld fit: La₀.₅Ba₀.₅CoO₃, HRPT pattern linked by its web address

The same fit as [La₀.₅Ba₀.₅CoO₃ on HRPT](../pd-neut-cwl_lbco-hrpt/index.md), but the experiment holds no data. It saves
the web address of the pattern instead, pinned to one commit of the data collection, with the file's checksum and
size ([ADR-0130](../../../dev/adrs/0130-copy-or-link-online-data.md)):

```text
_data_source.file_name pd-neut-cwl_lbco-hrpt-hrpt.xye
_data_source.url https://raw.githubusercontent.com/enhantica/edi-data/6a93c460e8164a82c6ef02e92f025d9edb68fa1f/data/pd-neut-cwl_lbco-hrpt-hrpt.xye
_data_source.digest 83c7f3d27d2e254367dd7dc3730261b9a5ebb811baaeed01fde050a7ba99be24
_data_source.bytes 45384
```

Before the fit edi reads the file from the data cache it shares between the app, the command line and Python, or
downloads it once and checks it against the checksum. A file whose checksum differs is refused.

## Three ways to run it

- **Command line:** `python -m edi fit docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project --dry`.
- **App:** open the project folder. The Experiment page says the data is not downloaded yet; press Download, or start
  the fit, which downloads it first. To make such a link yourself, see
  [Copy or link online data](../../guides/copy-or-link-online-data.md).
- **Python:**

  ```python
  import easydiffraction as edi

  project = edi.Project.load('docs/user/cli/pd-neut-cwl_lbco-hrpt_web/project')
  project.analysis.fit()  # downloads the pattern once, then fits
  project.display.fit.results()
  ```

The first run needs the network.

## What is checked

`expected.json` holds the references and pins of `pd-neut-cwl_lbco-hrpt` (`PROVENANCE.md` says why they carry over).
The project needs the network, so it is registered `offline: true` and runs only on request:
`python tools/checks/cli_projects.py --offline`.
