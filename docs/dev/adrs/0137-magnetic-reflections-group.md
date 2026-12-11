# 0137. Magnetic reflections group

- **Status:** Accepted
- **Date:** 2026-12-10
- **Implementation:** ✅ Implemented
- **Priority:** Medium

## Context

crysta leaves out a magnetic structure's reflections below a d it derives from the magnetic form factors, below which
every form factor stays under 1 % of its largest value, and lets each linked structure set that d by hand instead
(`_linked_structure.magnetic_d_min_mode` and `magnetic_d_min`). FullProf sets the same limit per phase and pattern with
`DLIM` on the phase's name line, which edi's `.pcr` import used to note and ignore. Users need to see the d in use and
change it.

## Decision

1. **A group of its own on Extra**, "Magnetic reflections", last in the tab, shown only while the experiment
   links a structure with magnetic moments to a powder pattern; a single crystal lists its measured reflections, so it
   takes no limit and shows no group. One row per such structure: its name, a Mode selector with **Auto |
   Manual | Full** (Auto and Manual are the words of Background's estimation mode), **Min d** in Å and a read-only
   **Reflections** count (point 5). The mode and d are columns of the linked
   structure, so the group is a view of `_linked_structure`, listed as the pseudo-category `magnetic_reflections`, the
   way the magnetic group symbols are on a structure's Extra.
2. **Min d always shows the d in use.** With Auto it is the d crysta derives, read-only. With Full, which calculates
   every magnetic reflection as edi did before, and with Auto when nothing is left out (an ion with ⟨j2⟩ in use is not
   cut, nor a Le Bail or Pawley structure), it is the smallest d of the measured range, read-only (the owner,
   2026-12-11). Choosing Manual starts from the derived d in the same undo step, so coming from Auto the pattern does
   not change until a d is typed; with nothing derived it starts from the smallest measured d, so Manual is always
   reachable.
3. **`.pcr` import and export.** A magnetic phase's `DLIM <pattern> <d>`, on its name line or in its `COMMANDS` block,
   sets that powder pattern's link to Manual with the d, also for a magnetic phase overlaid on a nuclear one; the
   export writes `DLIM` back for each manual link. A malformed `DLIM` refuses the file.
4. **Python** reads and sets `LinkedStructure.magnetic_d_min_mode` and `magnetic_d_min`, which reads the d in use and
   makes the link manual when set; `None` returns it to Auto, and the mode `full` sets no limit. Manual with no d starts
   as the group does. A single-crystal link refuses any mode but Auto, in Python and when a project is read. The command
   line uses the project's columns as saved.
5. **Reflections counts what the limit keeps** (the owner, 2026-12-11): the reflections crysta's calculated pattern
   paints with a magnetic part, each over its own peak window, on at least one point outside the excluded regions, with
   the mode and d in use, in every mode. A Le Bail or Pawley structure's stored intensities hold both parts and are
   never cut, so there it counts every reflection the pattern paints, and its Manual tooltip says Min d does not apply.
   A disabled structure counts 0, as it is not calculated. Its tooltip gives the count with no limit. It is counted from
   the current model whenever the group refreshes, after each change and each calculation, and never saved. Python
   reads it as `LinkedStructure.magnetic_reflections`.
6. **The d shown.** Full, and Auto when it derives no d, show the measured axis's smallest d, as the chart's d axis
   shows it: Bragg's law on the highest raw measured angle (no zero offset), or the time-of-flight calibration. Auto
   with a derived d shows that d, also when it lies below the measured range and so cuts nothing there. Manual starts a
   little lower, from the calculation's own span, so switching to it does not change the pattern.

## Consequences

- A project that sets no manual limit saves as before; the derived d is never written.
- A FullProf project with `DLIM` now calculates the reflections FullProf does.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
|---|---|
| A Min d column in Linked structures, blank for automatic | The owner chose the separate group, which shows the derived value |
| A "Min d" choice label instead of Manual | The owner chose Background's Auto and Manual words |
| A user setting for the automatic fraction | Manual already sets the d itself; a second knob adds nothing |
