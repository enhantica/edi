# The assistant during a fit

When you ask the assistant to fit your project, it runs edi's standard fitting sequence. ChatGPT, Claude and GitHub
Copilot use the same fitting code for a given project, scope and set of constraints. The model reads your request, asks
for missing information with a question card, and explains the result.

## What the sequence does

It frees the parameters your project marks as free, one group at a time, in the order that suits the experiment type:

| Experiment | Stages |
| --- | --- |
| Powder, constant wavelength | scale, zero and cell; background; peak profile; asymmetry; for X-rays the Kα ratio and absorption, only when you give an anchor for them; displacement; coordinates |
| Powder, time of flight | scale, offset and cell; background; calibration, only when anchored; peak profile; peak rise and decay; displacement; coordinates |
| Joint powder fits | scales and the shared cell; then background, calibration (time of flight), peak profile, asymmetry, and for X-rays the Kα ratio and absorption when anchored, for each dataset; then shared displacement and coordinates |
| Single crystal | scale for each dataset; extinction; coordinates; displacement |
| Magnetic structures, in any of the above | a last stage after the others: the magnetic moment components you mark free; magnetic form-factor coefficients only when you mark them free |

The free flags in your project are your choice of what to fit: the sequence fits those and no others, and the
assistant does not free more on its own. A project with nothing marked free has every parameter it can fit staged this
way, except in an experiment with a loaded instrument file. There the values of the instrument are never fitted: the
peak widths and asymmetry, the wavelength and the d-to-TOF terms stay as they are. Only the zero offset is, as it
belongs to each measurement. A size or strain model you chose for the sample is fitted. Without one nothing fits the
peak widths, and a message after the fit says so: if the measured peaks are broader than the calculated ones, choose a
model on the Experiment page and fit again. Without an instrument file the peak profile is fitted instead, and a size or
strain model stays as it is. A surface roughness model you chose is always fitted, at the end.

Parameters you hold, relations you set and the calibration you declare stay as they are. A stage with nothing to
fit is skipped, and the skip is listed in the result.

If your project has no background of its own (a line-segment background with fewer than two points, or no polynomial
terms), the sequence estimates one before the first fit, holds it for the first stage and fits it in the background
stage. A background you set is used as it is.

After each stage the sequence checks the fit before going on:

- the fit lowered the weighted residual, or kept it, and every value is finite;
- if a pair of free parameters has an absolute correlation above 0.99, the sequence discards the trial and refits a
  smaller set, giving previously accepted parameters priority. Parameters dropped this way get one more try together
  at the end of the sequence. Two parameters it had already accepted do not count while the fit ends at a limit of the
  model that depends on both, such as a peak width near zero, because the limit itself correlates them; nor do two it
  frees together in a fit that started at that limit and stayed there, as when Auto fit follows a fit;
- every value it changed is physical: positive scales and cell lengths, occupancies between 0 and 1, and a peak that
  keeps a width over the whole measured range. A negative displacement is judged once, at the end of the run: it is held
  at zero where the data do not determine it, and otherwise kept with a warning, and the run is called not physical;
- in a joint fit, the summed weighted chi-square stays the same or falls, and no dataset's chi-square rises by
  more than 2 % of its value before the stage.

After the last stage, one final fit with the same free parameters checks whether reduced chi-square has leveled off.
The report records whether the fit reached a plateau or hit the pass limit.

## The result

The panel shows the result as a card under the assistant's step, the same for every assistant: the outcome, the
reduced chi-square with the number of points and free parameters, the R factors, each parameter with its start, value
and uncertainty, and each stage with what it kept. The numbers come from edi's fit, not from the model's text.

The fit is one step in **Undo**: one Undo brings back the project as it was before the sequence, relations and free
flags included.

## When the sequence hands back

If a check fails in a way the sequence cannot resolve, it stops at the last stage that passed and says why: for
example, two parameters it had already accepted now correlate strongly, or a value became unphysical. The project keeps
the last accepted state. The assistant explains the reason and suggests what to try, such as holding a parameter or
giving an anchor. It does not work around the hand-back on its own.

A project that was already fitted well can end worse, because the sequence holds a parameter that the data do not
determine. When the weighted sum of squares ends more than 2 % above the start, edi gives your project back unchanged.
The report names both sums and the parameters it had held. Datasets fitted together are judged by their sum, so one of
them may end worse for the good of the others; the report then names it. Datasets fitted one by one are judged each.

## Where the assistant looks things up

Each assistant first searches edi's own sources: this version's user guide, the EasyDiffraction physics reference and
a short list of papers on fitting. It cites the page it used. When those do not answer, it may read public web pages.
Your measurements and file contents are never sent as search terms.
