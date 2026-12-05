# Crystallite fit freedom

The fixture uses one representative space group per Laue class, both hexagonal-axis settings of −3m, rhombohedral axes,
and each monoclinic unique axis. The low-symmetry cells have distinct lengths and the shape seeds have distinct dimensions
and nonzero angles. The powder observations give the command-line fit a bounded calculation. The oracle is the set of
independent model parameters.
[International Tables for Crystallography, table 3.1.2.1](https://onlinelibrary.wiley.com/iucr/itc/Ab/ch3o1v0001/sec3o1o2/)

Cubic rotations identify all three lengths. A single tetragonal, trigonal or hexagonal axis identifies the two in-plane
lengths. The orthorhombic frame fixes the axes while permitting three lengths for a prism or ellipsoid. A monoclinic
prism or ellipsoid can additionally turn about the unique axis, and its triclinic counterpart can rotate in three ways.
A round cylinder always has one diameter and one height. Its orientation is specified by its axis alone, which is fixed
or selected along a permitted axis except in triclinic symmetry, where it has two tilt coordinates. The size-distribution
factor is a separate scalar throughout.

The edit projects start from an explicitly free isotropic size term, a free strain term, and free and fixed instrument
fields. Separate CLI documents admit the independent shape terms and then challenge the loader with one redundant flag
at a time. Python and the application also exercise the writable parameters and a save/reopen.
