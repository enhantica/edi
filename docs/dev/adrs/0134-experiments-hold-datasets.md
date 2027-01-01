# 0134. Experiments hold datasets

- **Status:** Accepted
- **Date:** 2026-12-07, amended 2026-12-31 (the Experiments table in a narrow window) and
  2027-01-01 (a fitted calibration stays when data are loaded again)
- **Implementation:** The model, reader, writer, Python and app use the file's block grouping.
- **Priority:** High
- **Forward constraint (binding on new features):** an experiment is its file `experiments/<experiment>.edi`.
  Each block is a dataset or one of its detector banks. The file itself holds the dataset membership.

## Context

A measurement setup often gives several patterns: the five bank pairs of WISH, the files of a scan, several runs of one
instrument. edi stored each pattern as its own experiment block (its data, instrument calibration, peak shape and
background), one block per file, so the app listed a WISH measurement as five experiments, and a scan as one template
experiment with its files. The owner's design of 2026-12-07 makes an experiment one setup holding one or more datasets:
the Experiments table has a row per experiment with its dataset count, and a Datasets group lists the current
experiment's datasets.

Each bank keeps its own calibration, peak shape and background.
Experiment sets (ADR-0087) tie parameters across experiments of a series point; they stay as they are.

## Decision

1. **A `data_` block holds one pattern.** Blocks with the same `_edi.dataset_id` scalar in an experiment file are banks
   of that dataset. An unlabelled block is a dataset of its own. Parameters keep their block paths
   (`<block>.instrument...`); crysta calculates and fits each block as before.
2. **An experiment is its file.** `experiments/<experiment>.edi` holds its blocks in order:

   ```
   data_wish_1_10
   _edi.dataset_id wish
   ...
   data_wish_2_9
   _edi.dataset_id wish
   ...
   ```

   The file's name is the experiment's name. There is no membership table or list (the owner chose this over a loop in
   `analysis.edi`: with the points moving to HDF5 the files stay small, and a 1000-point × 100-bank sequential fit would
   otherwise carry 100,000 membership rows).
3. **Older projects open unchanged.** A file of one unlabelled block is an experiment of one dataset, named by its block.
   An older grouped file without dataset IDs still reads as one dataset per block.
4. **Reading is edi's, writing is crysta's** (ADR-0083): edi's reader cuts an experiment file at each `data_` header and
   records which file each block came from; crysta's saver writes each experiment's blocks into its one file.
5. **Renames and removals follow the members**: renaming a block keeps it in its experiment. A remaining unlabelled
   block becomes its own file. A remaining bank keeps its dataset ID and file. Load data's replacement stays in the
   experiment. Replacing measured data in a banked dataset replaces all its banks and retains its dataset ID.
   A bank that the file holds again keeps its own block in every file format; a new bank starts from the selected one.
   Its d-to-TOF conversion (offset, DIFC, DIFA and DIFB) is taken from the file term by term, except a term a fit gave,
   which stays (the owner, 2027-01-01). The same holds for an experiment of one pattern and for the template of a scan
   or a series.
   A fit gave the value when it has an uncertainty, or when it is still the value in the fit's list, as one fixed since.
   Another number from the file ends the uncertainty of the one it replaces, as a typed one does (ADR-0152).
   Once the data of that fit are replaced and the project is saved, nothing tells this of a fixed value, and the file's is
   taken. Messages names what was kept, and every value the file replaced, in one line each. A GSAS file's own rule is
   in ADR-0136.
   A standalone block cannot take the name of another experiment's file.
6. **Every route takes whole experiments.** Load experiment reads every block of a file as one experiment named by the
   file, Duplicate experiment copies every dataset of the selected one under new names, and Python's
   `add_from_edi_path` does the same. The Datasets group's Load data adds the chosen files to the experiment as new
   datasets; a dataset's own ▾ replaces its data.
7. **Python**: `project.experiments` lists the experiments. A standalone block keeps its existing API. An
   `ExperimentGroup` has `name`, `datasets` in file order and the attributes of its first dataset.
   A banked dataset exposes its ordered `banks`; a block name still finds the original block.
   Assigning an attribute to a group or a banked dataset is refused, naming the banks or datasets to set it on.
8. **Banks loaded together are put in order once.** `loaded_bank_order` puts the time-of-flight banks that one load
   makes by detector angle, the highest first; if one has no angle, by DIFC, the larger first; else by name with
   numbers counted. The app, experiment files loaded together, a file of several banks and
   `ExperimentFactory.banks_from_data_path` call it. The reader hands both on as the source
   declared them (data file, block, instrument file or typed answer); they are not saved. Banks alike and data that are
   not time of flight keep the order given. A saved project, a bank added later, replaced data and a changed angle move
   nothing.

## Consequences

- The app shows one row per experiment. For a single dataset with several banks the row shows the bank count.
  The chart selects datasets by point and banks within the selected point. A project with only one experiment
  and one multi-bank dataset needs only the bank selector.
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
  last scan mode on the chip. An experiment without measured data has no count chip anywhere: its Datasets cell offers
  Load ▾.
- In a window too narrow for its columns the Experiments table keeps them all and its remove button whole: Fitted gives
  way down to its mark and Instrument file down to its arrow, each under an icon whose tooltip has the title, then the
  name is cut in its middle (the owner, 2026-12-31). With a larger font or longer titles the name gives way further, then
  the space around the chips and the remove icon; the remove button never does. The arrow keeps a press area of 24 px by
  the row's height.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| A loop in `analysis.edi`, a row per dataset | Rejected by the owner: a membership row per dataset grows with every bank and point. |
| A folder per experiment, a file per dataset | Rejected by the owner: more files with nothing gained over blocks in one file. |
| A CIF 2.0 list of datasets per experiment | Rejected by the owner: still a membership list, and CIF 1 readers cannot read it. |
| Reuse experiment sets (ADR-0087) for the grouping | Rejected: a set ties parameters through a template; a setup's datasets need no shared values. |
