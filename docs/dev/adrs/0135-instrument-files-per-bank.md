# 0135. Instrument files per bank

- **Status:** Accepted
- **Date:** 2026-12-10
- **Implementation:** ✅ Implemented
- **Priority:** High
- **Forward constraint (binding on new features):** a file holding several banks or patterns is matched to an
  experiment's banks by detector angle, through `match_detector_banks`, never by number or order.

Amends [ADR-0129](0129-instrument-resolution-and-sample-broadening.md) (instrument files) and extends
[ADR-0134](0134-experiments-hold-datasets.md) (experiments hold datasets).

## Context

A time-of-flight instrument gives several banks, and one instrument file often holds all of them. Loading it meant
picking a bank from a menu, once per bank. The numbers do not help: Bank 1 of the WISH file edi ships is the detector at
152.83°, which is the fifth bank of the experiment.

## Decision

1. **Banks group.** An experiment whose shown dataset has several banks, or a series of them, shows **Banks (N)** under
   Experiments: number, name, 2θ, data file, instrument file. A click shows that bank in the chart and its selector. The
   name is Banks, as a series' datasets each hold banks.
2. **Load on an experiment's row** fills every bank of the experiment from one file. **Load on a bank's row** fills that
   bank alone. Several banks, in the file or the experiment, are shown first: a row per bank, the file's bank proposed
   for it, each to be changed or left out. Nothing changes before OK. All of them load or none does, as one Undo step.
   One bank into one experiment loads at once, as before, and is one Undo step too.
   In a series the files go to the template too, so the next fit starts from them; a series' bank shows its file of the run shown.
3. **Matching.** A file's bank is proposed for a bank of the dataset when their detector angles are **within 1°** and
   neither has another that near. Angles of one bank differ little between files: most are rounded, some to a whole
   degree (up to 0.5° off), and a calibration may give the mean angle of slightly different detectors. Banks of one
   instrument stand several degrees apart, so 1° never reaches the next.
4. **An unclear match is the user's.** Two banks of the file near one bank, or two banks of the dataset near one bank of
   the file, are proposed for none: nothing in the angles tells them apart, and a wrong calibration loaded silently is
   worse than a question. The preview names those banks, and the ones the file has nothing for. A bank left without
   a choice keeps its values. Different datasets of one experiment are matched apart, so each may take the same bank.
5. **One bank asked for** gets the closest angle, whatever the distance, since the user has said where the file goes. A
   file without angles (a constant-wavelength one) proposes nothing.
6. **A shared zero is said.** FullProf writes its last pattern's zero into every bank of a file. When several banks share
   one nonzero zero offset the preview names them and the value, and says whether loading takes it (GSAS and GSAS-II) or
   leaves each bank its own (FullProf, ADR-0129 item 7).
7. **The column** is **Instrument file** in both tables. Experiments shows it only when an experiment can hold an
   instrument file; a single crystal's cell is empty.
8. **A series' data files go to their banks the same way.** Several files chosen in a project of two or more
   time-of-flight experiments, each a bank, are grouped by name (ADR-0088) and each group goes to the bank at the
   angle its GSAS headers state. The groups of no bank are named in the dialog, and again after loading, and left out.
   A bank without files, or an unclear match, refuses the load. The experiments keep their model: nothing is
   estimated again. The GSAS files are converted into the project, per µs, as the fit of a series reads plain columns;
   the temperature a file states is read into each point's results.

   A FullProf import holds its ISIS intensities per ms (ADR-0096) and other files are per µs, so then the scales and the
   background are divided by 1000. The project does not record the unit, so this is done only when the two files clearly
   describe the same bins: in the range both cover, every row of both pairs one to one, with equal bin widths within
   rounding, under exactly one of two conventions, the same position or a lower edge beside a centre. In the
   old data the step to the next row is the width, as FullProf reads it. Centres do not tell the widths of the new bins,
   so these are the ones the GSAS reader divides by (ADR-0136); a file of another format gives none, and then the model
   stays as it is. Of the pairs
   measured in both files, zero counts included, at least half, and no fewer than two, must have positive counts about
   1000 times higher in the old data, and no more than one in a hundred, for counts near zero, may point to another unit.
   Otherwise the model stays as it is, so a change of unit together with another binning is not followed.

## Consequences

- A file for all banks loads once. Its numbering does not matter.
- A bank the file does not hold is named instead of taking a neighbour's calibration.
- A file of two banks at one angle (both sides of a detector, loaded apart) needs the user's choice.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Match by bank number or order | Rejected by the owner: the numbers of two programs differ, and a wrong calibration looks like a bad fit. |
| Always the closest angle | Rejected for a whole experiment: a bank the file lacks would take another's calibration. |
| A tolerance of 0.1° | Rejected: angles rounded to a degree would not match. |
| Keep the bank menu | Rejected: one bank at a time, and it shows no angle. |
