# The assistant during a fit

When you ask the assistant to fit your project, it runs edi's standard fitting sequence. The sequence is edi code, so
ChatGPT, Claude and GitHub Copilot reach the same fit from the same project: the model chooses no stage and no limit.
It reads your request, asks with a question card for anything only you know, and explains the result.

## What the sequence does

It frees the parameters your project marks as free, one group at a time, in the order that suits the experiment type:

| Experiment | Stages |
| --- | --- |
| Powder, constant wavelength | scale, zero and cell; background; peak profile; asymmetry; for X-rays the Kα ratio and absorption, only when you give an anchor for them; displacement; coordinates |
| Powder, time of flight | scale, offset and cell; background; calibration, only when anchored; peak profile; peak rise and decay; displacement; coordinates |
| Joint powder fits | scales and the shared cell; then background, calibration and peak profile for each dataset; then shared displacement and coordinates |
| Single crystal | scale for each dataset; extinction; coordinates; displacement |

A project with nothing marked free has every parameter it can fit staged this way. Parameters you hold, relations you
set and the calibration you declare stay as they are.

After each stage the sequence checks the fit before going on:

- the fit lowered the weighted residual, or kept it, and every value is finite;
- no two free parameters correlate above 0.99; if two do, the stage is fitted again without the newer of the two,
  which gets one more try with the whole model at the end;
- every value it changed is physical: positive scales and cell lengths, displacement not negative, occupancies between
  0 and 1, and a peak that keeps a width over the whole measured range;
- in a joint fit, no dataset gets worse by more than one unit of chi-square.

It stops when the last stage is done and one more fit no longer changes the reduced chi-square.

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

## Where the assistant looks things up

Each assistant first searches edi's own sources: this version's user guide, the EasyDiffraction physics reference and
a short list of papers on fitting. It cites the page it used. When those do not answer, it may read public web pages.
Your measurements and file contents are never sent as search terms.
