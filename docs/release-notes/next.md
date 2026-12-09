<!-- The notes of the next release from dev (ADR-0072), one line per change under ## Added, ## Fixed or ## Changed. -->
<!-- Example line: - What the user can now do `desktop` `web` followed by the comment interfaces: desktop,web -->
<!-- Interfaces and tags: desktop, web, python (py), cli-python (cli-py), cli-standalone (cli). Emptied after each release. -->

## Added

- An experiment holds its datasets: a scan or a series of several banks is one experiment in the Experiments table, the status bar and the dataset selector, which shows each dataset's banks `desktop` `web` <!-- interfaces: desktop,web -->
- A linked scan opens at once and downloads its files as you look at them and as the fit reaches them, with the download shown in the fit bar; Fit can start before every file is here `desktop` <!-- interfaces: desktop -->

## Fixed

- During a sequential fit every bank of a fitted point shows its calculated pattern, background, residual and peak ticks, not only the bank selected when the fit started `desktop` `web` <!-- interfaces: desktop,web -->
- Choosing one structure of many with the solo button or switching one on or off is one step to undo and recalculates once `desktop` `web` <!-- interfaces: desktop,web -->

## Changed

- Multi-bank examples now group detector banks under one experiment, with each bank keeping its own calibration and background. `desktop` `web` `py` `cli-py` `cli` <!-- interfaces: desktop,web,python,cli-python,cli-standalone -->
