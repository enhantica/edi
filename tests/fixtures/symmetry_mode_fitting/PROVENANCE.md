# Fixture provenance

The CoSiO child CIF is the ISODISTORT output for all distortions
at the Gamma point.


The CoSiO parent uses the published coordinates in the nuclear fixture.
The inverse checks use the captured symmetry directions and site multiplicities
to derive signed amplitudes for that cell. The alternate parent changes one
length, a Co coordinate and an O occupancy. The generator also derives the
ten-column displacive control by dropping the last column and setting its
coordinate displacement to zero.

```bash
python -m tests.fixtures.symmetry_mode_fitting.mode_parents
```

The WISH reference parent uses the Ho₂BaCuO₅ phase of the archived FullProf
`wish/fit/wish_parent.cif` in the undoubled Pnma setting. Choose the first
site of each species label, remove the translation duplicates, and map each
fractional y to `2y modulo 1`. Its b length is half the doubled parent length.
The four strain directions use the monoclinic child cell, with three lengths
and its one variable angle.
