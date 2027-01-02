# 0096. Import and export FullProf projects

- **Status:** Accepted
- **Date:** 2026-11-19
- **Implementation:** 🟡 Partially implemented — import on the desktop and in the browser
  ([ADR-0098](0098-project-import-from-other-programs.md) point 1) and export are built; the forms listed under
  "Refused" are not
- **Priority:** High

## Context

A FullProf control file describes phases, diffraction experiments and refinement directions. The
control file and observations are separate inputs. EDI already has project, structure, experiment
and reflection loaders (ADR-0052, ADR-0057 and ADR-0095), and the bundled FullProf intake skill
describes the equivalent manual construction through normal project actions.

## Decision

1. Load project > Import FullProf... reads a PCR file through the shared import base
   ([ADR-0098](0098-project-import-from-other-programs.md)), which also names the project after the
   PCR file and checks its parameter metadata. The result is a new, unsaved project with its
   measured data embedded; the user chooses where to save it. The browser has no import yet,
   because it needs a way to pick the companion files.
2. A legacy single-pattern project uses a same-stem companion or FullProf's recorded data filename.
   The multi-pattern format uses its declared filenames in pattern order. Companions reside beside
   the selected PCR. EDI uses its ordinary FullProf reflection reader for single-crystal INT data.
   The twin-capable layout uses the same native observations when every row is independent and
   uses the same scale. Grouped or multi-domain observations require a twin model.
3. Keep every point of a measured data file: `Thmin` and `Thmax` give the range of a calculated pattern only, as in
   FullProf (fp2k 8.50, every data format). Two of its formats lose points, and so do they here: `Ins=10` takes
   none from the first six lines of the file, `Ins=6` none from the last line. Preserve a calculated range,
   exclusion intervals, background basis, calibration, diffraction model and phase links. Use the
   native space-group and Wyckoff resolver to convert normalized
   FullProf occupancies to chemical fractions. Keep the source scale with the conversion required
   by the radiation and geometry. An independently corroborated legacy occupancy factor is
   removed from atomic occupancies and its square is applied to intensity scales and applicable
   Larson parameters. For an out-of-order interpolation block, retain the source order's
   segment coverage and represent a jump with adjacent single-precision positions. Rebase
   the active coefficients when native knots move. Emit each pattern's interpolation points
   and exclusions consecutively, which is the positional order read by FullProf. Resolve each
   contributing phase's profile selector against its pattern's default. Within one profile
   family, keep differing fixed instrument coefficients on the linked phase so calculation,
   fitting, native Save and FullProf export use those values. Separate the sample terms first
   as specified in ADR-0129. When the pattern has an instrument resolution file,
   fixed PCR corrections use their `_peak_correction` tags on the linked phase. The
   instrument file remains shared by the pattern. Identical instrument coefficients with the
   same refinement code share the bank's parameter. A time-of-flight Sigma-2, Sigma-1,
   Gamma-2 or Gamma-1 that varies independently in several phases imports as the first phase's
   shared width plus a varying sample size or strain term of the other phase, since FullProf adds
   the two on the same power of d. When other parameters share its codeword, a constraint keeps the
   term at the difference of the two refined widths. Any other instrument
   coefficient that varies independently in several phases still needs manual conversion. Keep the explicit FullProf
   `:R` axes as the native
   rhombohedral setting with a factor of nine on the nuclear powder scale. For substitutional
   occupancies, check the normalization plateau across the co-occupants of each
   crystallographic orbit. Two equal filled orbits and an ATZ matching the unnormalized atom
   table establish a common factor while retaining partially occupied sites.
4. A nonzero FullProf codeword identifies a signed shift within a refinement group. Retain the
   starting value and use native parameter aliases and affine constraints for shared shifts.
   Every importer writes such a constraint in its shortest form with the same value now and the same factors: `a = b`,
   `a = 2 * b`, `a = b + 0.5`, or `a = 0.5 + 0.333 * (b - 0.1)` where that is shorter, each number in the fewest digits
   that read back as the same double. A short form is taken only where the written text, evaluated as a calculation does,
   gives the start within one unit in its last place; elsewhere, as for two terms that nearly cancel, the starts are
   written out. A saved project keeps the form it was written in.
   Transform the refinement directions when equivalent profile coefficients change basis.
   A declared zero refined-parameter count imports a fixed model.
5. Compatible polynomial CW and TOF instrument resolution files supply values for the native
   instrument calibration and peak shape. Their effective values are exported inline. GSAS RALF
   ALT and ISIS FXYE observations use forward bin widths and keep uncertainty scaled with intensity.
   A TOF FullProf `Wdt` selects a hard window. The native Hann window adds a small padding
   equal to the Lorentzian area lost in its ramp, expressed as a width at the peak height.
   For a native cutoff `c` and taper fraction `f`, approximate the lost area by half the
   area of the unit-height, unit-FWHM Lorentzian between `(1 - f)c` and `c`. Export subtracts
   that padding and import solves the inverse. The native profile still uses its differentiable
   edge and measures the reach from its own TOF width.
6. Convert compatible commensurate magnetic descriptions through native signed symmetry
   operators and magnetic moments. The combined FullProf magnetic phase form can carry magnetic
   centering vectors and BNS setting information. Classical `SYMM`/`MSYM` pairs convert when
   the moment operation is a signed axial copy of the spatial operation. The legacy body-centered
   form supplies an additional spatial centering. Sites in a recognized magnetic table setting
   can carry beta tensors and moments in the same phase. For the archived rare-earth ion labels, keep the
   FullProf radial coefficients in the native magnetic table and recognize them on export. Use
   the same default ion as the native model on export. A FullProf zero-charge suffix reads as
   the neutral element in the native form-factor table. A combined magnetic atom row may carry
   its native scattering type and default form-factor status in a comment when the FullProf
   magnetic label alone cannot recover them. An external combined phase with several charge
   states uses distinct ion keys for those sites. A classical magnetic overlay keeps the types
   declared by its matching nuclear sites. The parent record, its setting transform and the
   ordered propagation rows travel in comments and use the native reader's admission rules.
   Preserve difference-pattern phases with zero nuclear scattering and export them with the FullProf
   `mag_only` phase qualifier. In a file of several patterns, a magnetic phase of its own (`Jbt=±1`,
   `Isy=-1`) with zero propagation vectors becomes a structure in P 1 with the phase's
   `SYMM`/`MSYM` operators, its moments and no nuclear scattering, as another phase of the same
   patterns; its codewords keep the cell, the scales and the moments that share them tied. The
   lattice letter of the phase's space-group symbol gives its centring vectors, since FullProf repeats
   the listed atoms by them; the rest of the symbol only generates its reflections.
   Its d-spacing limits (`DLIM`) set
   each pattern's link to a manual magnetic d limit ([ADR-0138](0138-magnetic-reflections-group.md)). A pattern switched off in `NPATT` is named and not read, with everything the
   phases give for it.
7. Report unsupported source terms and missing data before adopting the project. Verification uses
   FullProf's fixed-input calculated intensities on matched observations, with excluded rows
   removed from the metric. An active maximum-likelihood or unit-weight objective requires a
   corresponding residual. A nonzero or actively refined single-crystal `x-Lambda/2` term
   requires a harmonic-contamination correction. The bundled assistant skill also describes
   manual export to FullProf.
8. A symmetry-mode phase reads its `V_MODES` and `A_MODES` blocks as a displacive mode family,
   and its `M_MODES` and `MA_MODES` blocks as a magnetic one, with the atoms at their reference
   positions. The combined form (`Jbt=-6`, `Isy=2`) takes its group and parent from FullProf's
   database. A nuclear phase (`Jbt=6`, `Isy=0`) keeps its own space group. The PCR names no parent
   for it, so its mode labels give the k point by the irrep's letter, for example `[R]R4+`.

## Export

Desktop Export to FullProf and `export-fullprof` use the same core writer. The writer takes a
snapshot, evaluates the native relation graph, and publishes a new directory through the same
fresh-path primitive as a native project copy. It emits a PCR and one measured companion per
experiment. It writes FullProf XYDATA for measured powder patterns, a declared regular grid for
powder simulations, and INT for compatible single-crystal datasets. XYDATA ends at the last
measured point: FullProf 8.50 fits every record of the file, also one beyond the calculation range,
and evaluates the last channel in full without a record after it. Exports up to release 26.20 have such
a record, 0 with an uncertainty of 1, and the import leaves it out. A Chebyshev background of a measured
pattern is written for the interval of the exported data, the one FullProf takes, with coefficients that give
the same curve. That holds too when the export leaves out an unmeasured first or last point, which makes the
data shorter than the interval, and for the interval of the data in use, which excluded ends make shorter than the
data. The terms of an order mix only into the lower ones, so free terms stay free
when they are the lowest ones without a gap; other free or constrained terms of another interval are refused,
with that way out. The observation code selects
a scale slot in the INT group. The reader and writer use the native single-crystal calculation for
CW and TOF data and the verified FullProf Larson isotropic and anisotropic models. Profile,
background, phase scales, masks and geometry are mapped into the corresponding FullProf fields.
Instrument parameters (zero, wavelengths, calibration, profile widths, asymmetry) are written with
their current, fitted values, so FullProf starts where the fit ended. A PCR has no place for
standard uncertainties or agreement factors, so when the project holds a fit the writer adds
`fit_results.txt` beside it: the fit's reduced chi-square, its R factors overall and per
experiment, and every free parameter's value with its s.u. rounded by the project's rule. FullProf
does not read it, and the importer never looks for it. `export_notes.txt` says what was converted and what FullProf
calculates differently, as beside the other exports.

A native cutoff of 0 is the whole pattern. FullProf takes `Wdt` 0 for 3 widths at a constant wavelength and for one
point per reflection in time of flight (fp2k 8.40), so the export writes 2000 and 100 instead. In time of flight fp2k
gave NaN from 300 on. The import reads these numbers as the widths they are.

An X-ray sample displacement is written with `Ilo=-2`, FullProf's Debye–Scherrer geometry for X-rays. There `SyCos`
moves a line by cos 2θ, as `calib_sample_displacement` does; with `Ilo=0` FullProf takes the pattern for Bragg–Brentano
and moves it by cos θ (FullProf News, July 2011; the same in fp2k 8.50). `Ilo=-2` polarises by `Rpolarz` and has no
monochromator angle, so a displacement beside a monochromator angle is refused. The import reads such a file back,
with `muR`, which FullProf applies there as under `Ilo=0`.

An X-ray PCR gives f' and f'' of every atom type (`Nsc`, `ITY=2`), those EDI calculates with, since FullProf's own
are for a few tube lines only.

The fixed-input option emits zero active codewords for reproducible forward calculation.
Refinement export covers independent directions and native affine relations with one free source.
Use the native relation graph to identify these directions, including chains, before allocating
shared signed FullProf codewords in the target units. A nonlinear transfer or a dependent moved
by several independent variables needs a fixed export or a manual translation. The browser requires a separate multi-file output flow.

## Other conventions

Translate the observation mask using the actual grid and data dialect. Legacy D20
(`Ins=3`) rounds bounds inside the grid to the nearest channel. The D1B fit retains its
first channel when an exclusion ends exactly there. Measured CW XYDATA uses the channel
before each lower-bound lookup. Write XYDATA limits between consecutive grid coordinates
to address the same channels. An excluded channel can still appear in FullProf's profile
output with background-only intensity.

Time-of-flight XYDATA follows the same rule. It was measured with fp2k 8.50 on the SEPD example by giving one channel at
a time a huge intensity and watching chi-square: an edge belongs to the channel at or before it, an edge exactly on a
channel to the one before that, at the start, inside and at the end of the grid. The export therefore writes both edges
between channels for both kinds of pattern, which keeps the first and the last channel of an exclusion out of the fit.
The Co2SiO4 pattern excludes 150.05 to 180, and fp2k leaves its channel at 149.9953 out too; with the exclusion from
150.2 it fits it. Where `Ste` thins the file, the rule counts the channels that are left.

An exclusion with equal bounds names one channel, the nearest one in the file. Edges are matched to every channel the
file has. An exclusion that holds no channel is not written, because its edges could take in a measured channel when read
back on a grid of unequal steps. A zero uncertainty the data file gives marks a point that was not measured: the row is
kept in the data and no fit takes it (ADR-0126), whether or not the PCR excludes it. That holds in XYDATA beside rows of
two columns too. A file without any positive uncertainty is refused. An uncertainty that is zero because it was made from
a zero count (`Ins=5` without its own) says nothing about the point: such a row is left out where the PCR excludes it and
refused elsewhere, as FullProf reads it only there. A
one-channel exclusion is written as an interval inside that channel's bin, because FullProf needs one that is not empty.
The export leaves out the unmeasured channels (ADR-0126, point 5).

Reflections measured at one wavelength are read as FullProf reads them: an uncertainty of zero or below counts as 2 (in
the unit of the file's measured column). The project then holds that 2 as the reflection's uncertainty and the fit takes
it, as FullProf's does; the import says for how many reflections of which file.

Use FullProf's inversion-centred setting for bare origin-choice space-group symbols.
Preserve its explicit `:1` where supported. Read a space group given by its number as its
standard setting, as FullProf does, with the same `:1`/`:2` suffix rule. A phase's own
`Npr` replaces the job's for its pattern (the phases of one pattern must agree, since an
experiment has one profile family), and a constant-wavelength `Res=1`–`4` file's `PROF 7`
replaces the job's `Npr`, as fp2k 8.50 calculates (it selects profile 7 for a PCR with
`Npr=5` and a `Res=1` file). A phase's own `Npr` still wins over the file, and FullProf then
draws that phase with a shape EDI does not have beside a resolution file, so a phase `Npr`
other than 0 or 7 there is refused with that reason. Project a rounded magnetic special-site
coordinate onto the same stabilizer used for FullProf's occupancy multiplicity. This
keeps the converted site's occupancy normalization and expanded orbit consistent.
Map source names to valid native datablock keys before building links or parameter
identities. Native saves fill the inactive second-wavelength slots of a single-wavelength
X-ray project with the same defaults used by the ordinary EDI reader.

## What EasyDiffraction does not have

The import maps FullProf's model onto crysta's existing one (ADR-0098, point 6). The list
below is everything FullProf can describe that the import refuses, approximates or drops.
Each item is future work for crysta as a general feature, never a FullProf-only option.

### Calculated differently (the project imports, results differ)

- **D20 edge channels.** On the Ho₂BaCuO₅ D1B high-temperature pattern, FullProf 8.50
  uses the first channel in the fit and counts it in `N-P+C`. The profile output zeros
  that channel. Edi's residual includes every channel used in the fit. When the last
  background knot falls between the final two channels, FullProf keeps the initial
  penultimate background at the final channel during refinement. crysta evaluates the
  current background at every channel and extends the endpoint intensity past the final knot.
- **FCJ asymmetry.** crysta evaluates the continuous FCJ integral in the axial offset.
  FullProf truncates part of the integral and switches asymmetry off above `AsyLim`.
  The import maps the aperture values to crysta's profile, which has no `AsyLim` cutoff.
  For Ho₂BaCuO₅ at 32.08 K on D1B, a comparison at the same parameter values covered
  398 interior diffraction points. The difference between the weighted sums of squared
  residuals fell from 3.687 to 0.024 when both apertures were set to zero in both programs.
  The tight chi-square comparison uses symmetric peaks in both programs.
- **Bérar–Baldinozzi asymmetry.** crysta evaluates the width and angle of the correction
  at each reflection's 2θ, which keeps every reflection's integrated intensity. FullProf
  evaluates them at the pattern points and, judging from its output, uses the opposite sign
  of z and a different F_b. The import keeps P1 to P4 as crysta's A0, B0, A1, B1 with pseudo-Voigt (`Npr=5`);
  low-angle peak shapes differ.
- **Instrumental resolution file.** Its terms become the experiment's instrument
  resolution and the PCR's become a correction beside it, kept apart as FullProf keeps them
  ([ADR-0129](0129-instrument-resolution-and-sample-broadening.md)); until the IRF reader of
  that ADR lands, the import adds them and keeps the sums as before.
- **Anomalous scattering.** EDI takes f' and f'' of X-rays from Sasaki's table (1989) at the wavelength of the
  pattern. FullProf uses its own for a tube's Kα1 line, unless the PCR gives them (fp2k 8.50):

  | Wavelength (Å) | below 0.609 | to 1.4405 | to 1.836 | to 2.1896 | above |
  | --- | --- | --- | --- | --- | --- |
  | Line | Ag | Mo | Cu | Fe | Cr |

  So synchrotron and Co Kα intensities differ, by a few percent up to half near an absorption edge. The import
  warns, with the values of the element that differs most, from 1 % of an atom's intensity at the pattern's
  highest angle on. At the lines themselves only a few elements beside an edge differ that much, such as Ho with
  Cu Kα. Values that the PCR gives are not kept: the import refuses the file from 1 % of an atom's intensity at zero
  angle on, and names a smaller difference from 0.1 % at the highest angle on.
- **Dtt_1overD.** FullProf adds this term, divided by d, to a peak's time of flight. The import keeps the value, but
  the calculation does not use it, so each peak is calculated earlier by Dtt_1overD/d µs (d in Å), or later for a
  negative value. The import says so, and the report marks the value as not used.
- **Scattering lengths.** crysta uses its Sears neutron table; FullProf's built-in values
  can differ in the last digits.

### Refused (the import stops and names the item)

- Profiles: CW `Npr` other than the supported Gaussian, Lorentzian, pseudo-Voigt and TCH
  forms, TOF `Npr` other than the supported back-to-back forms, the FCJ profile `Npr=7`
  with FCJ terms written in the PCR, Bérar–Baldinozzi asymmetry with a profile other than
  pseudo-Voigt or together with FCJ, anisotropic size models, size terms on non-TCH
  profiles, or different profile families within one pattern.
- Instrument: resolution models the IRF reader of ADR-0129 does not read, the IRF
  directives and records it does not know, extra CW instrument
  terms (secondary absorption, wavelength terms), X-ray doublet or polarization
  coefficients outside the supported set, X-ray polarization geometry `Ilo`, a nonzero or
  refined `SyCos` of an X-ray pattern whose `Ilo` is not 3 or -2 (it follows cos θ, not
  cos 2θ), data formats
  `Ins` it does not read, `Job`/`Uni` axes it does not support.
- Sample: preferred orientation, TOF absorption (`ABSCOR2` and other models), X-ray
  absorption geometry, TOF extinction, single-crystal extinction laws other than the
  supported Larson forms, the single-crystal `lambda/2` contamination term.
- Data: an intensity correction file (`Cor`).
- Background: `Nba=-4` and other background forms with no crysta counterpart, a decreasing
  terminal interpolated background.
- Atoms and symmetry: tabulated scattering factors and X-ray form factors given in the PCR, f' and
  f'' given there (`Nsc`, `ITY=2`) that differ from EDI's by 1 % of the atom's intensity or more, the
  anomalous-scattering switch `Anm`, atom models `N_t` other than the supported ones, space groups and
  phase types it cannot resolve to a crysta setting, incommensurate or non-collinear
  magnetic propagation vectors, magnetic operator layouts, centrings, phases or form
  factors it cannot convert, `MAG_ONLY` without a combined magnetic phase, turbostratic
  layers, an overall B together with anisotropic displacements.
- Geometry: the correction of a flat sample smaller than the X-ray beam at low angles (`Sent0`).
- Refinement: parameter limits (`Nre`), restrained phases, refinement weighting `Iwg`
  other than the plain chi-squared, chi-squared weighting of single-crystal datasets,
  joint powder and integrated-intensity refinement, clustered powder reflections,
  external reflection models (`Irf`), the refinement geometry or search algorithm `Cry`
  other than profile or integrated intensities, a single-crystal dataset linked to
  several structures, nonpositive F amplitudes.
- Lorentz-polarization: a constant-wavelength pattern whose `Ilo` gives other intensities than the
  geometries 0, 3 and -2, which are read (3 and -2 take the polarized fraction from `Rpolarz` and no
  monochromator angle). `Ilo=-1` (data already corrected) is always refused, 1 with a `PSD` angle or
  `muR`, 2 with `muR` or an X-ray `Cthm`. FullProf does not use `Ilo` for TOF and integrated intensities.

### Dropped or converted with loss

- **Skipped points.** With `Ste` above 1 FullProf fits every `Ste`-th point of the data file. The
  import holds the same points, without the others, and says so.
- Codewords become free flags and native constraints. A codeword relation that is not
  affine with one free source cannot be written back on export (see Export).
- FullProf's output-only settings (print flags, Fourier maps, reflection lists) are not
  imported.
- A `COMM` title becomes the project title; other comment lines are not kept.

## References

- [FullProf PCR documentation](https://fpsuite-doc.readthedocs.io/en/latest/pages/pcr/pcr_main.html)
- [FullProf manual](https://www.ill.eu/sites/fullprof/downloads/Docs/FullProf_Manual.pdf)
