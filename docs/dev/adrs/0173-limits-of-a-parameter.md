# 0173. Limits of a parameter: what may be typed, and what the fit may reach

- **Status:** Proposed
- **Built:** no
- **Date:** 2027-01-02
- **Decided by:** the owner (two ranges, generous limits, B from −1, coordinates brought back); the rest is proposed
- **Kind:** reference
- **Read when:** you add a fit parameter, change a limit, or change how a fit ends, is shown or is saved
- **Theme:** fitting
- **Also under:** app interface
- **Binds:** pending
- **Check:** pending
- **Replaces:** none

Until built: [0010](0010-parameter-metadata-and-vocabulary.md) decision 3.

## Rule

1. Every parameter that a fit can free has a **physical range**, which says what a user may type, a **fit range**, which
   says what a fit may reach, and a **largest step**, the most it changes in one step of a fit. The values are those of
   the table [Limits of every parameter](../design/parameter-limits.md).
2. A default limit is there to stop nonsense, never to guide a fit. In doubt the wider one is taken.
3. A typed value outside the physical range is refused, and the old value stays. A value that a file brings is kept and
   named in Messages, as today.
4. **Min** and **Max**, in the table of the Analysis page and in a parameter's popup, are the fit range. They show the
   default and can be edited, tighter or wider. Min has to be below Max.
5. An emptied Min or Max goes back to its default, which stands in the empty field as a grey placeholder. An own limit is
   in the normal text colour.
6. A default that follows the value (*v* in the table) is taken from the start of each fit. Until then the field shows
   what it would be now.
7. Python has `fit_min` and `fit_max` on every parameter, the names of diffraction-lib; `None` brings the default back.
   `min_value` and `max_value` stay the physical range. The command line takes both from the project.
8. Fit ranges and largest steps hold inside the solution of each step: a parameter that meets a limit is held there and
   the others are solved again with it held. It is free again in the next step. Values are not cut off afterwards.
9. At the end of a fit, never between its steps, a value is brought to its usual form if the calculated pattern stays the
   same: a coordinate back into 0 to 1 by whole cells, an angle by whole turns, a negative size of a moment to the
   opposite direction. The saved project, the report and the tables hold only the value in its usual form.
10. A coordinate is moved only if everything that depends on it stays true:
    - Coordinates tied to it move by whole cells too. With y = x + 1/2 or y = 2x they do; with y = x/2 and one cell they
      do not, and then none is moved.
    - Distances, angles and symmetry codes are calculated again from the new place. A code that the user wrote is changed
      to name the same pair of atoms.
    - In a phase with a propagation vector that is not made of whole numbers, a whole cell turns the moment. The atom
      stays where it is.
11. In a scan each file's coordinate is given in the cell nearest to the file before, so a value that crosses 1 goes on
    to 1.01 in the plot and the results table. Only the structure shown after the scan is brought back.
12. A limit belongs to the free parameter. A value tied to it linearly carries its own fit range over to it. Any other
    tied value is judged after the fit.
13. A start outside its fit range is named before the fit. A default limit opens as far as the start; with an own limit
    the fit does not begin.
14. A parameter that ends at a limit is named in Messages with the limit, is marked in its cell, and has no s.u. The
    message says what to do: widen the limit, fix the value, or look for the cause.
15. Joint fits, fits of parts and scans use the same limits. In a scan, limits that follow the value are taken from each
    file's start. Auto fit keeps its own holds ([0171](0171-auto-fit.md)) inside them.
16. An edit of Min or Max is one step of Undo. Undo of a fit brings back all values as they were, coordinates included.
17. Some limits belong to the model and no user can widen them: a cell with a volume, widths and decay rates that are not
    negative at any data point, a size tensor that is positive, March's *r* above 0, the largest moment of an ion where it
    is known.
18. The slider moves inside the physical range. A value between the physical and the fit range is shown in red after a
    fit, as today ([0152](0152-a-finished-fit-is-judged-on-its-values.md)).

## How the defaults are tried

Every example is fitted from its own start and from disturbed starts, three times each: with the limits, with limits
twice as wide, and without limits. The disturbed starts move each free parameter by up to five of its largest steps,
with fixed random numbers.

- A fit that ends at a default limit is a fault of the limit.
- A fit that ends elsewhere with the limits than with the wider ones is a fault of the limit, too.
- A fit that is worse or slower than without limits is looked at one by one.

That all examples pass does not prove that every user's data will. So a limit that one of them comes near, within a
quarter of its range, is widened before the release.

## What changes

| Today | Then |
|---|---|
| [0010](0010-parameter-metadata-and-vocabulary.md) decision 3: the range says what a user may enter, not what a fit may return | It stays true for the physical range. A fit gets its own |
| 0010: moments are held to −12 to 12 in fits as well | One case of the fit range |
| [0017](0017-app-gui-design.md): Min and Max are read-only and show the range of entry | Rules 4 and 5 |
| 0017: a fitted value outside the range is kept and shown in red; limits in fits are named as later work | Kept and red stay; rule 8 is that work |
| [0053](0053-what-a-fit-can-free.md): each parameter's documented range | The physical range of the table |
| A file's `_fit_parameter` loop: start values only | Also `fit_min` and `fit_max` (question 2) |
| A U may be typed up to 10 Å², a B of 790 | Up to 0.127 Å², a B of 10 |

## Why

Without limits a fit can take a form factor to 1268 and a moment to 0.006 μB, or stop at its first step. A range alone did
not help in the trial: the fit had not ended after 40 steps. With limited steps four very different starts met in 14 to 22.

| Rejected | Because |
|---|---|
| One range for typing and fitting | A B of −0.4 is a useful end of a fit and a wrong thing to type |
| Cutting values off after a step | The other parameters were solved for a value that is not used |
| Transformed parameters, as in MINUIT | A start at a limit cannot leave it, and the s.u. there has no meaning |
| A wall at 0 and 1 for coordinates | An atom near the face of the cell sticks to it |
| Coordinates brought back at each step | Tied values and the step control see a jump |

Sources: TOPAS's default limits ([technical reference](https://topas-academic.com/technical_reference.pdf), section 2.18);
Coelho, *J. Appl. Cryst.* 38 (2005) 455, for limits inside the solution of a step; GSAS-II, which holds a parameter at its
limit.

## To be decided by the owner

| # | Question | Options | Recommended |
|---|---|---|---|
| 1 | An occupancy ends a little above 1 or below 0 | (a) Kept and marked. (b) Set to the limit, the rest fitted again. (c) At a shared site, the sum kept at 1 | (a), with a button in the message that does (b). A clear excess, more than three s.u., is only marked: it points to a wrong scale or element. (c) is a tie the user sets |
| 2 | What a file keeps | (a) Only limits the user changed. (b) All limits | (a): a better default then reaches old projects, and files stay short |
| 3 | Limits that follow the start (cell, scale, background) | (a) Taken anew at each fit. (b) Fixed at the first | (a): repeated fits can go on, and nobody has to widen a default |
| 4 | A start outside an own limit | (a) The fit does not begin. (b) The limit opens. (c) The value is moved to it | (a): both were the user's choice, so the user decides |
| 5 | The largest step | (a) Not shown. (b) In the popup under "More". (c) Python only | (a) at first, (c) if somebody asks |
| 6 | A limit wider than the model allows (rule 17) | (a) Refused as it is typed. (b) Accepted, the model's limit holds | (a): what stands in the field is what is used |
| 7 | An atom in a phase with a propagation vector (rule 10) | (a) Stays outside 0 to 1. (b) Moved, and its moment turned to fit | (a) in 27.2; (b) needs its own tests |
