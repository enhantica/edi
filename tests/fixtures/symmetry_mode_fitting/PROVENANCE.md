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
