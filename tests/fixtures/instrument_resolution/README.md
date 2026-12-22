# Instrument resolution references

The sampling axes and calculated intensities come from the GSAS-II revision in
`tools/deps/gsas-ii/pixi.toml`. The simulation uses a synthetic fluorite ceria
structure with the lattice constant and displacement factors from the FullProf
`ceo2mic.pcr` example. The example's isotropic B factors are divided by 8π² for
the CIF's U factors, then rounded to five decimal places. Background and
histogram scale are fixed. The size is 0.12 µm and the microstrain is 350 ppm,
with a purely Lorentzian contribution from each.

`gsas2_hb2a.instprm` is the HB-2A input from rietx's `tests/data`.
The files in `gsas2_written/` are that instrument as GSAS-II's own
`WriteInstprm` writes it, for bank arguments and Bank values that may differ.
`gsas2_written/generate.py` writes them in edi's GSAS-II environment and reads
each back with `ReadInstprm`; `expected.txt` lists the bank it selects and the
Bank value it returns.
`isishrpd.prm` is the ISIS HRPD `isishrpd.ins` from the ceria round robin,
with the extension changed to exercise the GSAS parameter-file entry point.
The fixture copies use LF lines. The HRPD copy omits the DOS end-of-file
record and the padding after the last populated column.

The pinned GSAS-II legacy reader zeros some TOF profile 3 coefficients.
Before calculation the generator restores `sig-0` and the three Lorentzian
coefficients from the selected bank's `PRCF 1` through `PRCF 3` records.
GSAS-II computes the Lorentzian contribution as `Z + X*d + Y*d**2`;
`X` in the simulated HRPD banks is 3.88 and 23.67 µs/Å respectively.
See the [GSAS profile term order](https://doi.org/10.1107/S0021889808025417),
[GSAS-II legacy reader](https://github.com/AdvancedPhotonSource/GSAS-II/blob/46b3d7b541d344f9506848c37b35737b1a87ddac/GSASII/GSASIIfiles.py#L311-L322)
and [GSAS-II TOF width law](https://github.com/AdvancedPhotonSource/GSAS-II/blob/46b3d7b541d344f9506848c37b35737b1a87ddac/GSASII/GSASIIstrMath.py#L3880-L3887).

The manifest records the input and output hashes and the parameters
used in each simulation. The `.npy` arrays are the simulated `x` and `ycalc`.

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

`generate_gsas_kernel_controls.py` runs the same pinned GSAS-II model and grid.
It replaces the CW FCJ quadrature with the FCJ integral in axial-displacement
coordinates. For TOF it evaluates the two sides of the exponential convolution
with opposite signs in the Lorentzian integrals. The original `ycalc.npy`
files are retained. The kernel control hashes in `gsas-reference.json` cover
the separate `kernel-control.npy` files. The parity gate compares these
three cases to the independent corrected controls at 1% relative L2 after
one global scale. The originals are labelled regression pins for the
known GSAS-II defects. The two direct cases below still compare against
unmodified `ycalc.npy`.

The bank 2 kernel control prepends 25 logarithmic grid points during
the calculation. GSAS-II then includes the ceria (664) reflection centred
at 19986.682 µs. The generator removes those points from the result and
checks the retained axis against the original. The edge gate separately
checks the first 200 µs of the original grid against that padded
reference using the scale from the remaining bins.


## Direct profiles from the pinned GSAS-II code

`generate_gsas_direct.py` leaves the installed GSAS-II kernels and legacy
reader untouched. It reads two authored instruments. The CW case uses the
HB-2A coefficients with SH/L 0.002 and the original nonzero sample terms.
The HRPD case uses bank 1 with zero instrument Lorentzian coefficients and
sample size 10 µm and microstrain 3 ppm. The moderate Lorentzian sample
contribution and the lower axial divergence stay in regimes where the
direct GSAS-II predictions can be compared at the same 1% relative L2
limit. The respective raw GSAS-II `ycalc` arrays are hashed under
`direct_profiles`. The two grids and the original kernel controls remain
available under `profiles`.

## Direct FullProf profiles

The original controls in `fullprof/` use the
FullProf CeO₂ `ceo2mic.pcr` model with the CW Res=1–3 polynomial inputs and
the bundled LaB₆ Res=4 table. TOF uses the PEARL ISIS polynomial IRF and
a positive, ordered table on the same proton-pulse instrument family.
Res=6 uses the S21 Si model and its Argonne crossover IRF with an explicit
zero quadratic term. The PCR supplies the epithermal linear calibration.
The thermal, crossover and rate inputs come from the IRF, with zero PCR
increments in those fields. This encodes the S21 values once. The
generator checks fp2k's indexed reflection centres against the S21
closed form and the silicon lattice. The TOF PCRs supply a nonzero Gaussian
sample contribution alongside their Sigma coefficients. The gate checks it
survives import as a distinct sample parameter. The synthetic observations provide a grid and fixed
uncertainties, and FullProf calculates with zero variable parameters.

The additional CW inputs are authored variants of the CeO₂ control.
`cw-res1-pv-header` supplies `Npr=5` in the job header and an external
Res=1 width law. FullProf records that it selects profile 7 for the
resolution law. `cw-phase-pv` keeps profile 7 in the job header and uses
profile 5 and mixing 0.42 for the phase. The numbered controls use 225
for fluorite and 62 for an authored orthorhombic cell with one atom on
a general position. FullProf reports those group numbers in its calculation output.
The comparisons use the existing 1% relative L2 limit after one global scale.

The two Res=5 reference calculations extend through 18475 µs so fp2k
generates the CeO₂ (220) reflection centred at 17897.652 µs. Its wing
reaches the original fit range. Both comparisons still score the complete
original 2520–17600 µs axis emitted by fp2k, with one global intensity
scale and a 1% relative L2 limit. The manifest hashes the original Edi
inputs and, for these cases, the expanded FullProf inputs separately.

Run `generate_fullprof_references.py /path/to/fp2k /path/to/run-directory`
with the FullProf.2k 8.50 executable. The generator records the version,
binary SHA-256, exact input hashes and raw `.prf` hashes. `profiles.npz`
stores the printed axis and Icalc columns. The packet names 8.40 as its
independent reference version. Requalification with that executable uses
`--version 8.40`.

## Generated instrument grammar controls

The grammar generator uses seed `77025` for mixed spellings and enumerates
the finite spelling, separator and framing partitions used by the supported
instrument profiles. A plain source establishes the control for each format.
Equivalent spellings use the same authored numbers, generated with decimal
arithmetic. Each invalid source edits one token or record in its control.
These tests check calibration, source provenance and atomic refusal through
the ordinary instrument load and project save APIs.

- CIF 1.1 follows the [IUCr syntax, especially Numeric and the CIF grammar][cif11].
  CIF 2.0 adds its heading, compound values and Unicode canonical caseless
  names, with save frames that cannot nest. The
  [powder CIF dictionary][pdcif] defines the TOF polynomial columns. The
  instrument model supports only its documented powers, so a non-integral
  power is a model refusal even though pdCIF's power is a Real. [CIF 2.0 syntax][cif2]
- FullProf uses the [FullProf manual, Res-dependent IRF records][fullprof],
  CrysFML's `Pow_IRF.f90` at libraries `3e996f4c9` and
  [Fortran list-directed input][fortran]. Comma separators and repetition
  belong to numeric lists. A slash or null slot cannot replace a required
  calibration value.
- Legacy GSAS uses the archived HRPD fixed record identifiers and the
  [GSAS-II legacy PRCF reader][gsas]. INSTPRM follows
  `ReadInstprm` and `WriteInstprm` at the same pin for section headers,
  semicolon-separated records and numeric versus character fields. Python's
  [float and int string grammars][python] provide the numeric reference.
  Edi requires one complete calibration and refuses ambiguous or corrupt
  records even where an external reader falls back to a default.
- MAUD follows the archived `instruments.mdb` examples,
  `InstrumentBroadeningPVCaglioti`'s coefficient vectors and
  `DataFileSet`'s scalar range bounds at libraries `3e996f4c9`.
  CIF lexical forms give the nominal numbers independently of the loader.

[cif11]: https://it.iucr.org/Ga/resources/Ga_cd/specs/version1.1/cifsyntax.html
[cif2]: https://journals.iucr.org/j/issues/2016/01/00/aj5269/
[pdcif]: https://github.com/COMCIFS/Powder_Dictionary
[fullprof]: https://www.ill.eu/other_sites/fullprof/downloads/Docs/FullProf_Manual.pdf
[fortran]: https://www.intel.com/content/www/us/en/docs/fortran-compiler/developer-guide-reference/2023-2/rules-for-list-directed-sequential-read-statements.html
[gsas]: https://github.com/AdvancedPhotonSource/GSAS-II/blob/46b3d7b541d344f9506848c37b35737b1a87ddac/GSASII/GSASIIfiles.py
[python]: https://docs.python.org/3/library/functions.html#float

Record-accounting cases also exercise the CrysFML writer's keyed CW laws
and counted tables, the two legacy GSAS profile-record spellings, and the
INSTPRM writer's sample metadata in a TOF section. FullProf's unlabelled
Res=2 and Res=3 files use degrees. The CrysFML keyed laws use 2θ/100
as described in `Pow_IRF.f90`, so their degree coefficients use the
corresponding powers of 100. CIF2 canonical caseless names must survive
dispatch to a MAUD reader in both a single-format and a mixed document.
