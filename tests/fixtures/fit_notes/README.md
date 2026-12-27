# A saved fit with something to say

`stored` is written by hand: a fit result with a B clearly below zero (Si) and a B smaller than its
uncertainty (O). The measured points are a constant; no fit of them gives these values.

`notes.txt` holds the lines every interface shows below the results, written by hand in the words agreed
for them. No program wrote them.

`angle-absorbed` is the project of that name in `tests/fixtures/auto_fit_negative/projects.py`: iron from
textbook formulas in a sample that absorbs, which its model does not say, so B fits clearly below zero.
Auto fit keeps two steps on it: the fit of everything, and the one with B held at 0.
