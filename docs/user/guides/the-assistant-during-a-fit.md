# The assistant during a fit

When you ask the assistant to fit your project, it runs edi's [Auto fit](auto-fit.md), the same one as the **Fit**
button. ChatGPT, Claude and GitHub Copilot therefore reach the same result for the same project and the same choices.
The model reads your request, asks for missing information with a question card, and explains the result.

## What you can tell it

- **What to fit:** tick the **Free** boxes, or name the parameters. The assistant frees nothing more on its own. With
  no box ticked, Auto fit chooses.
- **What to hold:** name a parameter that must keep its value, for example a wavelength from a standard.
- **What you know:** the Kα ratio, the calibration or the absorption is fitted only when you give the assistant
  something independent to fix it by, such as a standard.

For a sequential scan it runs the scan as **Fit** does, with your template.

## The result

The panel shows the result as a card under the assistant's step, the same for every assistant: the outcome, the
reduced chi-square with the number of points and free parameters, the R factors, each parameter with its start, value
and uncertainty, and each step with what it kept. The numbers come from edi's fit, not from the model's text.

The fit is one step in **Undo**: one Undo brings back the project as it was before, relations and **Free** boxes
included.

## When the fit cannot go on

The project keeps the last good result, or comes back unchanged when there is none. The assistant gives the reason and
suggests what to try, such as holding a parameter. It does not work around the stop on its own.

## Where the assistant looks things up

Each assistant first searches edi's own sources: this version's user guide, the EasyDiffraction physics reference and
a short list of papers on fitting. It cites the page it used. When those do not answer, it may read public web pages.
Your measurements and file contents are never sent as search terms.
