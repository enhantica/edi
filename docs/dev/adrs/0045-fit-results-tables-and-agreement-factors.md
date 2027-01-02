# 0045. Fit results tables and agreement factors

- **Status:** Accepted
- **Date:** 2026-10-21
- **Implementation:** ✅ Implemented
- **Priority:** Medium

## Context

The "Least-squares fit results" dialog listed everything in one table: the minimizer, the status, the time, the
iterations, the reduced χ², then every R factor, then each dataset's R factors and χ², then each phase's. With five
datasets the table ran off the bottom of the screen, the same factor appeared once per dataset in a long column, and
"%" was repeated in every label. The R-factor names were written flat (Rwp, R_Bragg) everywhere in the app.

## Decision

1. **Two tables.** The summary table keeps the rows down to the global reduced χ²: the overall status, the fitting
   time (written `1.3 s`), the iterations and the goodness of fit. The minimizer is not listed; the status bar names
   it.
2. **The agreement table.** Below the summary, one column per factor in the order FullProf prints them: R<sub>p</sub>,
   R<sub>wp</sub>, R<sub>exp</sub>, cR<sub>p</sub>, cR<sub>wp</sub> (background-corrected), then R<sub>Bragg</sub> and
   R<sub>F</sub> once per linked structure, the structure named under its header with its coloured icon. The global
   row ("All datasets") comes first, then one row per dataset with its coloured experiment icon. With a single
   dataset the global row is left out, since it would repeat the dataset's own. A factor that is not defined for a
   row, such as a phase factor over several datasets, stays empty. There is no χ² column. Several single crystals
   fitted together have the global row too, with R(F²) and wR(F²); their reflections are counted per dataset only.
3. **Per cent once.** The headers carry no "%"; one line under the table says that all R values are in %.
4. **The dialog fits the screen.** A long dataset list scrolls inside the agreement table.
5. **Subscripts everywhere.** Every R-factor name the app shows is written with its subscript through Qt's rich
   text: the dialog, the dataset line above the chart and the Report page. The stored texts stay plain, so search
   and the written reports are unchanged; the subscript is added where the text is drawn.
   Since 2026-12-27 (the owner) this holds for every index in the app: also R<sub>int</sub>, R<sub>sigma</sub>,
   B<sub>iso</sub>, U<sub>iso</sub>, B<sub>eq</sub>, U<sub>eq</sub>, H<sub>G</sub>, H<sub>L</sub> and
   F<sub>M⊥</sub> in table titles, field titles and parameter names, and in the names and column titles of the HTML
   report. A digit index is its own character (C₂, j₀), so it needs no rich text. In a report only the title of a row
   or a column is drawn so, and in it only the quantity it starts with: a value, an experiment or an atom named `H_G`
   stays as its user wrote it.
6. **The Report page's background** is the Text tab's.
7. **Notes below the tables** (the owner, 2026-12-26). What the user must know of a single or joint fit stands in at
   most four lines below the tables, then "and N more"; nothing to say, no line, and never a popup. "Not physical", in
   red: a value that cannot be true, with its uncertainty and what may be missing. A displacement less than two s.u.
   below zero has "Zero within its uncertainty." instead. "Held at 0", in amber: Auto fit held it, with the value it
   would have had, until the user changes it. "Not determined", in amber: the uncertainty is larger than the value, or
   the data do not tell it. "Start changed": the fit began with larger moments than the file has, as the data could
   not tell those from zero; it gives both values, and not for a term held at the end. Such a fit always runs from the
   given values too and keeps the lower end, so the line, and the report's "Starting values adjusted", name a start
   only where its end was kept; its iterations count both runs. "Not determined" names each parameter with its row
   ("background point at 165°", "atom O B iso"), a size or strain coefficient by its basis label ("phase lamno3 strain
   S400"), at most six of them, a longer list as five "and N more", and says what to do: a background point near which
   the fit used no data kept its value and is fixed or removed, so all such points are named; of the others so many
   must be fixed. That it had no data is the fit's own finding, a derivative of zero at every point, so a later change
   of the excluded regions does not alter it; a point moved since the fit and a reopened project get the general
   advice. A value of one dataset of a series has the dataset with its name. The app, the reports, Python and the
   command lines take these sentences from `edi::rank_notes`. A value the user keeps fixed has no line. The row
   "Undetermined" of the first table is gone.
8. **Steps of Auto fit.** After Auto fit a button "Show steps" stands beside OK, where "Show evolution" is after a scan. It
   lists each step with its mark (kept, taken back, held), its parameters in plain words, χ² after it and one line with the
   reason. A plain fit has no steps, and a run without a fit has no button.
9. **One table of words.** `edi::fit_notes`, `edi::fit_steps` and `edi::FitWords` (`fit_notes.hpp`) make both from the
   project and the report of the run. The app, Python (`notes` and `steps` of `fit_sequence()`), the command lines, which
   print the notes below their tables, and the assistant's report and tables read them. A new kind of note is one row there. The app
   holds the report for the shown fit only: a reopened project has the notes that follow from its values, and no steps.

## Consequences

- Comparing datasets is reading one column instead of finding the same label several times.
- A scan's summary keeps one table; its factors are in the Evolution tab.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| Keep one table and group the rows by dataset | Rejected: still too long for several datasets, and the same factor is still hard to compare. |
| A χ² column in the agreement table | Rejected by the owner: χ² is in the summary, and it is not a per-cent factor. |
| Write the subscripts into the stored texts | Rejected: the reports and the search read the plain texts. |

## One fit clock in progress and results

Single and joint fits show the engine's IterationRecord.elapsed_ms as progress and its recorded
fitting_time when finished. GUI queueing, frame presentation and result publication do not advance
that solver clock. Previously the running display used a wall timer and then changed to the engine's
shorter duration, so the displayed time could go backwards at completion. Scan runs retain the wall
clock for the entire run, matching their existing run summary. No recorded solver durations change.

## Result table sizing

The agreement table's natural width comes from model text measured with its font, factor headers,
column spacing and padding. It never reads fitted cell widths: fitting lays out cells using the
assigned table width, so feeding that result back into the dialog's width creates a binding cycle.
The dataset column receives its measured width plus spare room computed from the independent area
width; it never reads the table's assigned width back. The viewport cap reads the window's width
directly, independently of the popup overlay's layout, and
continues to follow window resizes. Other content-sized tables follow the same direction: measure
inputs first, assign geometry afterwards (the existing third-party components table does this too).
The shared natural-text measurement helper reads the model's count, never the view's count: reading
the view can flush a pending layout and re-enter the width or column binding during row removal.
