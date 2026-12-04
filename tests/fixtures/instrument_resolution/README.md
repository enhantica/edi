# Instrument resolution references

The sampling axes and calculated intensities come from the GSAS-II revision in
`tools/deps/gsas-ii/pixi.toml`. The simulation uses a synthetic fluorite ceria
structure with the lattice constant and displacement factors from the FullProf
`ceo2mic.pcr` example. The example's isotropic B factors are divided by 8π² for
the CIF's U factors, then rounded to five decimal places. Background and
histogram scale are fixed. The size is 0.12 µm and the microstrain is 350 ppm,
with a purely Lorentzian contribution from each.

`gsas2_hb2a.instprm` is the HB-2A input from rietx's `tests/data`.
`isishrpd.prm` is the ISIS HRPD `isishrpd.ins` from the ceria round robin,
with the extension changed to exercise the GSAS parameter-file entry point.
The fixture copies use LF lines. The HRPD copy omits the DOS end-of-file
record and the padding after the last populated column. The manifest records the input and output hashes and the selected GSAS-II bank
values. The `.npy` arrays are the simulated `x` and `ycalc`.

From the repository root, regenerate into a separate directory and compare the
manifest and arrays:

```bash
pixi run --locked -m tools/deps/gsas-ii/pixi.toml python \
  tests/fixtures/instrument_resolution/generate_gsas_reference.py /path/to/outputs
```

Data source for `isishrpd.ins`: [Ceria size–strain round-robin data](https://mysite.du.edu/~balzar/s-s_rr.htm).

## Sharp-standard transfer

The original ceria measurements come from the round robin's Birmingham
(Langford), ILL D1A (Hewat), and ISIS HRPD (Daymond) data. The generator selects
the measured 220 line from each sharp and broadened pattern. It normalizes the
three Langford ranges by the counting time from Table 1 and uses GSAS-II to
decode the HRPD histogram. The three columns are the position, intensity and
its uncertainty. The target values are the zero-strain volume-weighted
Rietveld sizes in Table 4. The gate uses a 10% relative tolerance for its
single-line comparison with those whole-pattern sizes.

[Balzar et al. (2004), tables 1 and 4](https://doi.org/10.1107/S0021889804022551).
