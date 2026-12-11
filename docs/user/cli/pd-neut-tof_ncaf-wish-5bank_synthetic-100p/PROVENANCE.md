# Provenance

The series was made by crysta's `tools/datagen/build_seeded_series.py` from edi's
`pd-neut-tof_ncaf-wish-5bank_start-fullprof` project with `--points 100` and the defaults otherwise: point k is the
project calculated with the cell multiplied by 1 + 2·10⁻⁵ k and bank b's scale by 1 + 0.002 k (b + 1)/5, with noise
of the measured uncertainties from the seed 20261115. Only the project's name and description were changed after.

## Experiment and banks

The WISH experiment is stored in `project/experiments/wish.edi`. Its bank blocks are
`wish_1_10`, `wish_2_9`, `wish_3_8`, `wish_4_7`, `wish_5_6`. Their block IDs still identify the bank-specific settings
and parameters in the analysis and fit results.
The same bank blocks serve as the templates for each point in the series.

## Fit comparison

`expected.json` pins the final machine-report values from the original split-file project at `bea46d532`,
using the native CLI with `--threads 4 --report machine`. Both layouts produced identical `results.csv`
for all 100 points and identical numerical results for all 500 bank rows in `results_experiments.csv`.
