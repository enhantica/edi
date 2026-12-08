# 0129. Experiments hold datasets

- **Status:** Accepted
- **Date:** 2026-12-07
- **Implementation:** 🟡 Partially implemented: the model, the reader, Python and the app; the write waits for crysta's
  saver of several blocks per experiment file
- **Priority:** High
- **Forward constraint (binding on new features):** a dataset is a `data_` block; an experiment is its file
  `experiments/<experiment>.edi`, holding one block per dataset. Nothing may list an experiment's datasets anywhere else.

## Context

A measurement setup often gives several patterns: the five bank pairs of WISH, the files of a scan, several runs of one
instrument. edi stored each pattern as its own experiment block (its data, instrument calibration, peak shape and
background), one block per file, so the app listed a WISH measurement as five experiments, and a scan as one template
experiment with its files. The owner's design of 2026-12-07 makes an experiment one setup holding one or more datasets:
the Experiments table has a row per experiment with its dataset count, and a Datasets group lists the current
experiment's datasets.

Each bank still has its own calibration and peak shape, so a dataset keeps everything an experiment block holds today.
Experiment sets (ADR-0087) tie parameters across experiments of a series point; they stay as they are.

## Decision

1. **A dataset is a `data_` block** with everything an experiment block holds today. Its parameters keep their paths
   (`<dataset>.instrument...`); crysta calculates and fits datasets as before.
2. **An experiment is its file.** `experiments/<experiment>.edi` holds one `data_` block per dataset, in order:

   ```
   data_wish_1_10
   ...
   data_wish_2_9
   ...
   ```

   The file's name is the experiment's name. There is no membership table or list (the owner chose this over a loop in
   `analysis.edi`: with the points moving to HDF5 the files stay small, and a 1000-point × 100-bank sequential fit would
   otherwise carry 100,000 membership rows).
3. **Older projects open unchanged.** A file of one block is an experiment of one dataset, named by its block, as before.
4. **Reading is edi's, writing is crysta's** (ADR-0083): edi's reader cuts an experiment file at each `data_` header and
   records which file each block came from; crysta's saver writes each experiment's blocks into its one file.
5. **Renames and removals follow the datasets**: renaming a dataset keeps it in its experiment; an experiment whose
   datasets are all removed is gone, and one left with a single dataset becomes that dataset's own file again. Load
   data's replacement stays in the experiment. A dataset of no experiment never takes the name of an experiment of
   several: rename, load and save refuse it, as the two would share one file.
6. **Every route takes whole experiments.** Load experiment reads every block of a file as one experiment named by the
   file, Duplicate experiment copies every dataset of the selected one under new names, and Python's
   `add_from_edi_path` does the same. The Datasets group's Load data adds the chosen files to the experiment as new
   datasets; a dataset's own ▾ replaces its data.
7. **Python**: `project.experiments` lists the experiments. A one-dataset experiment is its block, as before; a group is an
   `ExperimentGroup` with `name`, `datasets` (its blocks, in order) and the attributes of its first dataset.
   `project.experiments['<dataset>']` still finds a block by its dataset name.

## Consequences

- The app shows one row per experiment and a Datasets group; the chart selectors pick an experiment, then a dataset.
- Python code naming blocks keeps working; code counting `project.experiments` on a grouped project counts experiments.
- A dataset's file is its experiment's, so tools that took one file per block read the experiment's file instead.
- The closed dataset selector shows the dataset name with its number, colour and fit mark. The open list aligns these
  pieces and any extracted values in columns. Both lines end with **Start** for the start dataset. File labels and
  Start radios belong to the Datasets table. A file whose stem is already shown uses just its extension.
- Experiment flasks are grey. Scan dataset flasks share the app's blue and other dataset flasks use their measured
  pattern colours. The Fitted columns are as wide as their title and cell padding permit. Both tables and selectors
  draw fitted, partially fitted and unfitted marks at the same diameter. The experiment selector shows partial
  progress as a fitted/total count, which the table also provides in the status tooltip. The dataset-count chip
  takes its icon from the group's fitting mode. Selecting Single to fit one scan dataset leaves the group's
  last scan mode on the chip.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| A loop in `analysis.edi`, a row per dataset | Rejected by the owner: a membership row per dataset grows with every bank and point. |
| A folder per experiment, a file per dataset | Rejected by the owner: more files with nothing gained over blocks in one file. |
| A CIF 2.0 list of datasets per experiment | Rejected by the owner: still a membership list, and CIF 1 readers cannot read it. |
| Reuse experiment sets (ADR-0087) for the grouping | Rejected: a set ties parameters through a template; a setup's datasets need no shared values. |
