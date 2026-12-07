# 0129. Experiments hold datasets

- **Status:** Accepted
- **Date:** 2026-12-07
- **Implementation:** 🟡 Partially implemented: the model, the reader, Python and the app; the write waits for crysta's `_experiment` loop
- **Priority:** High
- **Forward constraint (binding on new features):** a dataset is an experiment block; an experiment is a named group of
  datasets declared in `analysis.edi`. A project without the declaration opens unchanged, one experiment per block.
  Nothing may store an experiment's datasets anywhere else.

## Context

A measurement setup often gives several patterns: the five bank pairs of WISH, the files of a scan, several runs of one
instrument. edi stored each pattern as its own experiment block (its data, instrument calibration, peak shape and
background), so the app listed a WISH measurement as five experiments, and a scan as one template experiment with its
files. The owner's design of 2026-12-07 makes an experiment one setup holding one or more datasets: the Experiments table
has a row per experiment with its dataset count, and a Datasets group lists the current experiment's datasets.

Each bank still has its own calibration and peak shape, so a dataset keeps everything an experiment block holds today.
Experiment sets (ADR-0087) tie parameters across experiments of a series point; they stay as they are.

## Decision

1. **A dataset is an experiment block.** Its file, its parameters and every path naming it are unchanged
   (`experiments/<dataset>.edi`, `<dataset>.instrument...`). crysta calculates and fits datasets as before.
2. **An experiment groups datasets.** `analysis.edi` declares the groups in one loop, a row per dataset, keyed by the
   dataset:

   ```
   loop_
   _experiment.id
   _experiment.datasets
   wish wish_1_10
   wish wish_2_9
   ```

   A dataset belongs to at most one experiment. The experiments' order is the order of their first datasets among the
   blocks; a block no row names is an experiment of its own, named as its block, holding that one dataset. An experiment's
   name may not be the name of another experiment's dataset.
3. **Older projects open unchanged.** A project without the loop is read as one experiment per block. Saving writes the
   loop only when some experiment holds more than one dataset or is named apart from its dataset.
4. **Reading is edi's, writing is crysta's** (ADR-0083): edi reads the loop with the rest of `analysis.edi`, and crysta's
   writer saves it, as it saves `_experiment_set_member`.
5. **Renames and removals follow the datasets**: renaming a dataset renames its row, removing one removes its row, and an
   experiment whose datasets are all removed is gone.
6. **Python**: `project.experiments` lists the experiments. A one-dataset experiment is its block, as before; a group is an
   `ExperimentGroup` with `name`, `datasets` (its blocks, in order) and the attributes of its first dataset.
   `project.experiments['<dataset>']` still finds a block by its dataset name.

## Consequences

- The app shows one row per experiment and a Datasets group; the chart selectors pick an experiment, then a dataset.
- Python code naming blocks keeps working; code counting `project.experiments` on a grouped project counts experiments.
- The loop adds one more thing a rename or removal must keep in step.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| One file per experiment holding every dataset's data and parameters | Rejected: every parameter path and crysta's experiment model would change, for no physics gain. |
| Reuse experiment sets (ADR-0087) for the grouping | Rejected: a set ties parameters through a template; a setup's datasets need no shared values. |
| edi appends the loop after crysta's save | Rejected: edi does not write project files; crysta's writer is the one writer. |
