# The assistant during a fit

When you ask the assistant to fit your project, it runs **Auto fit**, as the button does. ChatGPT, Claude and GitHub
Copilot use the same fitting code for a given project, scope and set of constraints. The model reads your request, asks
for missing information with a question card, and explains the result.

## What Auto fit does

The free flags in your project are your choice of what to fit: Auto fit fits those and no others, and the assistant
does not free more on its own. It fits them all at once. When a scale is among them it does so twice: from your
values, and once more after a fit of the scales alone. The lower end that passes the checks is the result. When
neither can be kept, it fits your parameters in the groups below. The second fit is stopped once it has taken twice the
iterations of the first one, unless it is lower by then, and a message says so.

With nothing marked free, Auto fit chooses the parameters and fits them in groups, one after the other:

| Group | What is fitted |
| --- | --- |
| Cell, background and peak widths | cell lengths and angles, zero or time offset, background, the main width terms, beside the scale |
| Peak shape | the other width terms, mixing, asymmetry |
| Rise and decay | for time of flight |
| Scale and background | the scale of each phase |
| Atomic coordinates | |
| Corrections | absorption, roughness, extinction or preferred orientation, when the project has them on |
| Atomic displacements | |
| Magnetic moments | then the cell of a phase that has magnetic peaks alone |
| All parameters at once | |

A single crystal has no profile, so it begins with the scale. A group that cannot be fitted as a whole is tried again
in two parts. After the groups Auto fit tries the corrections your project does not have: surface roughness, absorption
and extinction. One stays only when the data clearly need it, and the table of the report shows it. Preferred
orientation is tried too but never added: when it would improve the fit, a message asks you to check whether your sample
has it.

At the end the parameters that were held are asked once more. If some are still held after that, or the peak shape is not
physical, everything is fitted once more from your own values. That fit is kept only when it ends more than 1 % lower and
passes the checks. When it was lower but did not pass, a message gives its reduced chi-square and the reason. Datasets
fitted independently have no such last fit.

Auto fit never frees an occupancy or a wavelength by itself. In an experiment with a loaded instrument file the values
of the instrument are never fitted: the peak widths and asymmetry, the wavelength and the d-to-TOF terms stay as they
are. Only the zero offset is, as it belongs to each measurement. A size or strain model you chose for the sample is
fitted. Without one nothing fits the peak widths, and a message after the fit says so: if the measured peaks are
broader than the calculated ones, choose a model on the Experiment page and fit again. A background with more than one
point for ten data points is not fitted either, and a message says so: tick it to fit it.

The scale of a phase with magnetic peaks alone follows the scale of its nuclear phase, so that its moments can be told.
With several nuclear phases that is the one with the parent space group of the magnetic phase. When it is not known, the
scale can be held at your value, and a message says that the moments depend on it.

Parameters you hold, relations you set and the calibration you declare stay as they are.

If your project has no background of its own (a line-segment background with fewer than two points, or no polynomial
terms), Auto fit estimates one before the first fit and then fits it. A background you set is used as it is.

After each fit Auto fit checks the result before going on:

- the weighted residual did not rise, and every value is finite;
- a parameter the data do not tell is held, and a Lorentzian width below zero is held at zero. The hold stays only
  while the fit is as good with it;
- a phase whose scale is not clearly above zero is not seen: of it only the scale is fitted, and the rest is asked at
  the end;
- every value it changed is physical: positive scales and cell lengths, occupancies between 0 and 1, and a peak that
  keeps a width over the whole measured range. A negative displacement and a pseudo-Voigt mixing outside 0 to 1 are
  judged once, at the end of the run: held where the fit is as good with that, and otherwise kept with a warning, and
  the run is called not physical;
- in a joint fit, the summed weighted chi-square stays the same or falls, and no dataset's chi-square rises by
  more than 2 % of its value before the fit.

A run makes at most 60 fits. When it reaches that, it keeps the best result so far and says so. If that happens before all
parameters were fitted together, the run is handed back and lists the parameters it did not reach.

## The result

The panel shows the result as a card under the assistant's step, the same for every assistant: the outcome, the
reduced chi-square with the number of points and free parameters, the R factors, each parameter with its start, value
and uncertainty, and each step with what it kept. The numbers come from edi's fit, not from the model's text.

The fit is one step in **Undo**: one Undo brings back the project as it was before Auto fit, relations and free
flags included.

## When Auto fit hands back

If no fit can be kept, Auto fit gives your project back as it was and says why: for example, a value became
unphysical, or the fit did not converge. The assistant explains the reason and suggests what to try, such as holding a
parameter or giving an anchor. It does not work around the hand-back on its own.

A project that was already fitted well can end worse, because Auto fit holds a parameter that the data do not
determine. When the weighted sum of squares ends more than 2 % above the start, edi gives your project back unchanged.
The report names both sums and the parameters it had held. Datasets fitted together are judged by their sum, so one of
them may end worse for the good of the others; the report then names it. Datasets fitted one by one are judged each.

## Where the assistant looks things up

Each assistant first searches edi's own sources: this version's user guide, the EasyDiffraction physics reference and
a short list of papers on fitting. It cites the page it used. When those do not answer, it may read public web pages.
Your measurements and file contents are never sent as search terms.
