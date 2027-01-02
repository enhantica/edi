# Saved project references

These are saved-file regression pins produced by [generate.py](generate.py) with the app before the Type column change.
Their file hashes are in `reference.json` and `compact-reference.json`.

`project/` retains the original cobalt project's complete data for the save/load gate. `compact-project/` uses the
geometry in [ui_input.js](ui_input.js): two cobalt sites and one oxygen site. The smaller input keeps UI actions focused
while retaining sites of the same element and a site without a magnetic moment.

`compact-saved/d20.edi` is the experiment of `compact-project/` as a save writes it today: every value and row of the
reference, in its place, under the names and the order of categories of format 6 (edi ADR-0129). It was written from the
reference, not taken from the app. `saved/d20-head.edi` is the same for the experiment of `project/`, up to its data
rows, which a save leaves as they are.

The structure of both projects holds what the rounding of a cosine left in the Cartesian frame of a right-angled cell,
such as `0.000000000000000293915`. Today's frame has exact zeros there, and a save writes `0`. The tests replace only
those calculated numbers (`exactZeros` in `tests/unit/app/ExperimentText.js`) and compare every byte of the structure.
