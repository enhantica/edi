# pd-xray-cwl_latp-bm01_scan — provenance

The owner's LATP project: 73 constant-wavelength synchrotron X-ray patterns (λ = 0.69687 Å) measured on BM01 at ESRF,
fitted in sequence with three phases, Li1.3Al0.3Ti1.7(PO4)3 (R-3c) and two AlPO4 phases (C222₁ and P6₃mc). The owner
made it in edi's app and gave it to edi for its examples on 2026-10-22.

## Sources

- **Data and model:** the 73 patterns (`scan/*.dat`) and the edi project fitted to them, measured on
  BM01 at ESRF and provided by the project owner with the project; licence not recorded.
- **Template pattern:** `data/bm01.xye`, the measured points of `latp_312.dat`, sha256
  `c38da76cc5e20e988d6a6122992b5cbad05330f961d6a85ccf8c4ffc53ede875`; same origin and licence.

## What changed from the owner's project

Naming, session state and the template dataset; every free flag, constraint, excluded region and scan data point is as
the owner left it, and every parameter value is one of his fitted values.

- `project.edi`: the name, title and description follow the other examples (`pd_xray_cwl_latp_bm01_scan_73f`,
  "LATP [R-3c] / AlPO₄ [C222₁] / AlPO₄ [P6₃mc] · BM01 @ ESRF"), with the instrument BM01, the facility ESRF and the
  example tags. The creation and modification dates and the uncertainty format are kept.
- `analysis/analysis.edi`: the last fit's results (`_fit_result`, `_fit_result_bank`, `_fit_result_phase`), its start
  values (`_fit_parameter`) and its correlations are removed; the fitting mode, aliases, constraints and scan settings
  are kept.
- Removed files: `analysis/.edi-set-aside/`, `analysis/scan-run.json`, `analysis/scan-notes.csv`,
  `analysis/results-provenance.csv`, `analysis/results.csv` and the empty `reports/` folder.
- `scan/*.dat`: each file's header line naming its path on the facility's file system is removed;
  the data lines are unchanged.
- The project links its 73 patterns instead of holding them: `experiments/bm01.edi` names the data collection entry
  `pd-xray-cwl_latp-bm01_scan-scan-files`, with the number of files, their total size and the digest of their list, and
  the template reads `latp_312.dat` from it. `scan` is what the collection publishes as that entry, and
  `data/bm01.xye` the template's pattern that the Python tutorial loads.

- The template: the owner's `experiments/bm01.edi` still held the data of an earlier file, `latp_001.dat`, on an
  intensity scale about 40 times below the scan files, with the values fitted to it, while the scan's template file
  was `latp_312.dat`. Opened, that template's calculation sat about 40 times below its measured pattern. The template
  experiment now uses `latp_312.dat`'s data (`_data_source.file_name latp_312.dat`), and every free value in
  `structures/` and `experiments/bm01.edi` is the owner's own fit of `latp_312.dat`, from the scan results his
  session wrote (73 files, one row each), at the uncertainty rule's precision as edi saves them. A single fit of the
  template then converges in 5 iterations to R<sub>wp</sub> 4.51 % and reduced χ² 1.4223·10⁸ (his run: 1.4226·10⁸),
  and the sequential run reproduces his reduced χ² for every file within 2·10⁻⁴.

The reduced χ² is in the 10⁷–10⁸ range because the files' third column, the integration's own error, is small: about
1.8·10³ at the strongest peak (9.8·10⁸), a median 0.03 √I over the fitted range, so R<sub>exp</sub> is about 0.0005 %.
R<sub>wp</sub> is the measure to read for this case.

## The check against FullProf

`expected.json` checks the scan's template file, fitted alone as a single fit (`"template": true`),
because FullProf's reference is a fit of that file alone.

FullProf and edi write the Bérar-Baldinozzi asymmetry in different forms, and no mapping of the four
coefficients makes them agree; crysta tracks this difference in the asymmetry convention as a known issue.
So `expected.json` compares the full model with FullProf's on R<sub>wp</sub>, within 5 %, and on the number
of free parameters only. Every other fitted value is compared on a second fit of both programs with the four
coefficients fixed at 0: the record's `asymmetry-off` variant against FullProf's fit in
`knowledge/fitting/fullprof/pd-xray-cwl_latp-bm01_scan/asymmetry-off/`.

With the asymmetry off, the cells of the two weak AlPO₄ phases have flat, many-basin directions: the LATP peaks lose
their asymmetric tails, and the minor phases' cells shift to absorb them. Both programs fit the same 57 parameters from
the same start. edi moves the C222₁ cell by about 0.1 Å, to the same place from either start; FullProf keeps both
phases' cells within 0.006 Å of the start, also with a ten times tighter tolerance. Evaluated by either program, edi's
result is the lower: FullProf's own R<sub>wp</sub> is 4.70 % at edi's values and 4.71 % at its own. The LATP phase's P1
Biso moves with those cells. So in the `asymmetry-off` variant the five AlPO₄ cell lengths and P1's Biso are regression
pins of edi's result, labelled as such, while every other LATP-phase value stays a FullProf reference. That fit also ends at crysta's limit of two resumed descents after a
convergence verdict the final polish disproves, with every value settled (a refit from its end converges at the same
values), so the variant's expected status is `max_iter`.

**Re-pinned 2026-11-07.** Under Shift/s.u. a fit now also needs the full undamped step to be below the tolerance, and a
χ² plateau tries that step once before it ends the fit. Pins retaken with `python tools/checks/cli_projects.py` linked
against crysta `4643af79`, `OMP_NUM_THREADS=1`: iterations 5 → 7; reduced_chi_square 142232098.8 → 142228766.8;
asymmetry-off iterations 27 → 24; asymmetry-off reduced_chi_square 152635133.0 → 152451074.4. The `asymmetry-off` fit
now converges, so its expected status is `done`.

**Re-pinned 2026-11-11.** The default stop rules are now the χ² change and Shift/s.u. together (Shift/s.u. counting only
after two consecutive iterations), and the project no longer declares the Shift/s.u. rule alone; the default descent now
runs fast descent and the ladder for three iterations each from the start and continues with the one at the lower χ².
Measured with `python -m edi fit --report machine --verbosity full` linked against crysta `edab5435`,
`OMP_NUM_THREADS=4`: iterations 7 → 4; asymmetry-off iterations 24 → 18; asymmetry-off reduced_chi_square 152451074.4 →
152450774.8. No `reference` value moved.

**Re-pinned 2026-12-25.** The scan reads its patterns from the collection, the profile terms have their new names, and the
engine moved on. The template file fitted alone, linked against crysta `4722d56e`, `OMP_NUM_THREADS=1`, ends at the same
numbers in the command line, the Python library and the app: iterations 4 → 3; reduced_chi_square 142228766.8 →
142233552.7, 3.4·10⁻⁵ higher, within what the stop rules tell apart. The `asymmetry-off` pins were not measured again.
No `reference` value moved.
