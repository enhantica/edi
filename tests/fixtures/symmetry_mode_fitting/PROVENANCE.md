# Fixture provenance

The CoSiO child CIF is the ISODISTORT output for all distortions
at the Gamma point.


The CoSiO input retains its published mode labels, matrices and signed
amplitudes. The generator derives the ten-column control by dropping the last
displacive column and setting its coordinate displacement to zero.

The family-list control has a P1 child, a cubic parent record and an identity
transform. Its cubic reference length is the root mean square of the three
child lengths. The independently normalized diagonal strain directions are
(2, −1, −1), (0, 1, −1) and (1, 1, 1). The no-displacement control puts its
sites on fixed cubic positions while leaving occupancy available.

```bash
python -m tests.fixtures.symmetry_mode_fitting.mode_parents
```

The WISH reference parent uses the Ho₂BaCuO₅ phase of the archived FullProf
`wish/fit/wish_parent.cif` in the undoubled Pnma setting. Choose the first
site of each species label, remove the translation duplicates, and map each
fractional y to `2y modulo 1`. Its b length is half the doubled parent length.
The four strain directions use the monoclinic child cell, with three lengths
and its one variable angle.
