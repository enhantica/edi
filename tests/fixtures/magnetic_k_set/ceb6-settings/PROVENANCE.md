# CeB6 candidate settings

These are candidate structures, captured from the CeB6 parent with k = (1/4,1/4,0)
and (1/4,1/4,1/2), parent cell 4.1396 Å, Ce at 1a and B at 6f with x = 0.2.
The parent site was selected for Ce moments, with zero starting moments.
The working cell is 4a,4b,2c. MAGNDATA entry 3.13 gives the same cell for its
published CeB6 model, which has a different magnetic group.

Stokes and Campbell's [ISO-MAG 1.4 BNS Table 1](https://isotest.byu.edu/magnetic_table_bns.txt)
gives the standard signed operators for 57.387 P_bbcm and 62.450 P_anma.
Bilbao lists the same BNS identities for [Pbcm](https://cryst.ehu.es/cryst/magnext.php?from=mwyckpos&magtr=2&radical=57&radical_label=Pbcm)
and [Pnma](https://www.cryst.ehu.es/cryst/magnext.php?from=mwyckpos&magtr=8&radical=62&radical_label=Pnma).

The group and affine setting are checked by conjugating each ISO-MAG operator
by the captured child transform and enumerating the image of the standard
translation lattice modulo the working lattice. Each expanded child group has
64 signed operations. This is a check of the candidate setting and group, distinct
from the published model at MAGNDATA 3.13.

The files are the same inputs qualified by the crysta fixture generator
`tests/fixtures/magnetic_k_set/verify_ceb6_settings.py`.
