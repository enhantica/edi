# 0024. Parameter aliases and constraints: crysta decides, edi keeps the text

- **Status:** Accepted
- **Date:** 2026-10-05
- **Implementation:** ✅ Implemented — the rows, the loader, the conversion to crysta, load-time checking,
  dependence marks, the free-flag rule, the fit write-back and undo of dependents, the Python surface, and the app's
  display of constrained parameters (ADR-0019's amendment)
- **Priority:** High
- **Forward constraint (binding on new features):**
  - edi never parses an expression and never decides whether a parameter is dependent: crysta's public API answers
    both, and a refusal carries crysta's code.
  - A new place that converts the model for crysta carries the aliases and constraints with it.

**Amended by [ADR-0053](0053-what-a-fit-can-free.md):** the free-flag warning for a dependent also names the reason, and
the other reasons a fit cannot vary a parameter come from crysta's rule.

**Extended by [ADR-0087](0087-experiment-sets-and-shared-parameters.md):** the "Same for all experiments" and "Phase
ratios shared" switches write ordinary alias and constraint rows.

## Context

diffraction-lib names a parameter with `analysis.aliases.create(id=, param=)` and ties parameters with an expression,
`analysis.constraints.create(expression='biso_Co2 = biso_Co1')`. The CoSiO tutorial needs that tie. Its own
evaluation runs the text through an interpreter.

crysta now holds every relation between parameters in one graph: the space group's ties, the cell's, and the user's
constraints. It reads and writes the `_alias` and `_constraint` loops, parses each expression into a typed tree with a
closed grammar, orders the relations, refuses a cycle or a parameter set twice, applies the values, keeps dependents
out of the fit's free set and gives each dependent an e.s.d. from the fit's covariance. edi saves, calculates and fits
through crysta (ADR-0019 already reads crysta for the symmetry ties).

## Decision

1. **Rows.** A project keeps `aliases` (`id`, `parameter_unique_name`) and `constraints` (`id`, `expression`,
   `enabled`) as text. An omitted constraint id is the alias left of the `=`, as diffraction-lib reads it. A renamed
   alias is renamed in the expressions that use it.
2. **Conversion.** Every conversion of the model for crysta carries the rows: calculation, fit (single, joint and
   scan) and save. crysta writes the loops.
3. **Checking and marks.** The loader, and every edit of the relations, asks crysta to check them. A refusal is a
   `DomainValidationError` carrying crysta's code (`crysta.domain.constraint_*`). Each `Parameter` carries a
   `Dependence` mark from crysta's graph: independent, fixed or tied by symmetry, or constrained.
4. **Free flag.** A dependent stays dependent. A loaded free flag on one is cleared with crysta's warning
   `crysta.domain.dependent_free_ignored`; setting one free warns the same way and changes nothing. crysta saves a
   constrained dependent holding a nonzero s.u. as `v(su)`, so a load reads that bracket as its s.u. and
   clears the flag without the warning.
5. **Values and e.s.d.s.** After any edit the app runs crysta's applier (`apply_relations`). A Python edit of the
   relations writes no value: it leaves the computed categories stale, and the next read or calculation applies the
   relations before it computes anything, the geometry included, and a value its range refuses refuses the read. A
   structure or parameter reaches its project through a link every collection holds: the project makes it in every
   constructor and sets it on every collection after a build or an assignment, a collection passes it to the
   structures and experiments it admits and takes it back from one that leaves, and destroying the project clears it.
   A reader checks that the project still holds what it reached. One no live project holds is set by no relation: its
   former mark is cleared and it can be freed. After a fit, the dependents' values and e.s.d.s are
   copied back from crysta by unique name, each dependent's previous e.s.d. kept in memory so undo restores it.
   At every other time a dependent's e.s.d. follows from its sources as ADR-0152 point 4 says.
6. **Python.** diffraction-lib's names: `Alias` (`id`, `parameter_unique_name`, `param`), `Aliases.create(id=,
   param=)`, `Constraint` (`id`, `expression`, `lhs_alias`, `rhs_expr`), `Constraints.create(expression=, id=None)`,
   `enabled`, `enable()`, `disable()`, `show()`, and `Parameter.user_constrained` / `.symmetry_constrained`. Two
   differences: a taken id is refused (diffraction-lib replaces the row), and `Constraint.enabled` is per row, so
   `enable()` and `disable()` set every row. `create` asks crysta first; a refused row is not added. `Alias.param`
   returns the parameter as the ordinary field getters do: attached to its row and keeping its owner alive.
7. **Currentness.** The alias and constraint rows are inputs of every computed category and of stored geometry: a
   declaration write, an equal rewrite included, makes them stale, and a calculation or fit result taken before it is
   not published (`relation_inputs` in the canonical encoding, beside the calculation and geometry inputs). The
   parameters the aliases name are an expression's only sources, so their values are inputs too, and a site's Wyckoff
   letter is a geometry input because a geometry read applies the symmetry relations. The project is an input as
   well: stored geometry, a geometry window and the computed categories stay current only while their structure or
   experiment has the same owning project (or none, both times) and that project has the same alias and constraint
   lists. A first row in a list that never held one is a change, so a project that gains its first declarations, a
   structure moved to another project, and one whose project was removed or destroyed all read as stale. A
   calculation's result carries each dependent's value as its relations gave it, and publication writes those values
   with the computed categories.
8. **Undo.** Each app edit of the relations records the rows before it and every parameter state it changed. The app
   bar's Undo restores the newest recorded change, so relation edits and fits undo in the order they were made. A
   relation undo is an `Edit` built from that record (`restore_relations`), as a fit's is built from its start state
   (`undo_fit`); a parameter removed since refuses it with nothing written. A record is dropped only when its restore
   succeeds, so a refused undo keeps it, and Undo is disabled while a fit runs.
9. **Rows.** The app applies a row when it is left, and asks before a constraint ends a free state or changes a
   value. A new constraint links the first two aliases of one kind. Closing asks before a row not applied is lost.
   While a table's question is open, a fit, a save, a report and a project export are refused with its title. It counts
   as cancelled when its page goes or its project is set aside.
10. **Displacement values of two kinds.** A constraint names displacement values of one kind only: B, U, or the terms
    of a β tensor. crysta refuses one that ties two kinds, also through another parameter, and never converts it. A new
    or changed constraint is refused. A changed atom type stays, so that a tied pair can be moved from B to U one atom
    at a time: the constraint is named, and nothing is calculated, fitted or saved until it is repaired or switched
    off. Versions before 27.1 could save such a project, so the app, Python and the command line all open it: its
    values stay as saved, and a warning names the constraint. The same wait holds there until the constraint is
    changed, switched off or removed. In Python an edited expression stays too, and Python warns once when it or a
    changed atom type makes such a constraint. In a project whose constraints do not hold, a change to one constraint
    or to an alias's parameter is refused only for a problem it adds. Undo of a saved fit is refused, and nothing
    changes, when the project opened with a constraint that does not hold. It is there again once the repaired project
    is saved and opened.
11. **What leaves takes its names along.** Removing an experiment or a structure also removes, in the same step, every
    alias whose parameter goes with it and every constraint that uses such an alias. So does every other change that
    takes a parameter out of the model: a row removed, a phase unlinked, and another type or model chosen (peak
    profile, background, absorption, surface roughness, extinction, atomic displacement, the experiment's own type).
    Aliases and constraints that do not touch what goes stay as they are. A parameter that stays keeps its value, its
    uncertainty and its free or fixed state: none becomes free because the constraint on it went. An experiment that
    takes new data under another name keeps the aliases that spell its parameters in full, which follow the new name
    as after a rename; one in the short spelling goes, with its constraints. Nor does an alias in the short spelling
    ever come to name a parameter of another structure: it takes the full name, or goes. `remove_with_names` is the
    one function, for the app and for Python. Undo of the step brings all of it back; choosing the earlier type again
    does not. The removal of an experiment with measured data has no Undo (ADR-0149), and its question names what goes
    along. A removal without a question says it in Messages, and Python warns. Making a magnetic structure a Crystal
    does the same for what it removes (ADR-0078). In the app, removing one phase from an experiment still refuses
    while an alias reads that phase's size, strain or texture (ADR-0129); Python removes them together and warns.
    Loading an instrument file refuses while an alias reads a term the file does not have. A file deleted by hand
    takes nothing along: the project is refused, and the message names the aliases and constraints to delete from
    `analysis/analysis.edi`.

## Consequences

- One parser and one rule set serve the engine, the CLI, edi's Python surface and the app.
- The loader now refuses a project whose relations cannot hold, with the same code crysta's own loader gives. The
  app's open is the exception: it keeps such a project, as an edit can leave one, and its calculation refuses with that
  reason until the relations are fixed, so a project saved with an alias to a removed parameter can still be opened and
  repaired.
- A constraint that ties displacement values of two kinds is an exception everywhere, as released versions saved it
  (point 10). While it waits, no command changes a file of the project's folder, a save in place included. A
  report is not written there either: it would replace the saved one without its calculated pattern.
- A project file that flags a symmetry follower free loads with a warning and saves the flag bare.

## Alternatives considered

| Alternative | Verdict (why rejected / deferred) |
| --- | --- |
| Parse or evaluate expressions in edi or Python | Rejected: a second parser drifts from crysta's, and an interpreter runs arbitrary text. |
| Keep edi's own cell and position completion beside crysta's applier | Rejected: two rules for the same dependents. |
| Replace a row on a taken id, as diffraction-lib does | Rejected: ids are unique within a collection everywhere else in edi. |
