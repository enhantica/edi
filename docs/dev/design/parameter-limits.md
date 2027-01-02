# Limits of every parameter

The table of [ADR-0173](../adrs/0173-limits-of-a-parameter.md), which says how the limits work. Proposed, not built. It
holds all 150 parameters that a fit can free. When it is built, the numbers live in `ParameterSpec` and this page is
made from them.

- **v** is the value: at the start of the fit for a range, now for a step. **h** is the distance of two neighbouring
  data points, **Y** the highest measured intensity of the pattern.
- **Physical** is what a user may type. "None" is no limit. **Fit range** is what a fit may reach, the default of Min and
  Max. **Largest step** is the most a value changes in one step of the fit.
- **TOPAS** is its table of default limits ([1], Table 2-1). There, *Val* is the value of the present step, so a range
  such as v ± 0.2 moves along with the value and limits the step. "–" means that the table has no entry.
- **Ends in our examples** is where the fits of 74 shipped examples ended on 2 January 2027, one run of each from its
  own start: 4,348 values. Every start and every end lies inside the proposed fit range.
- **The trial** is a fit of Co₂SiO₄ at 2 K with limited steps, started with moments of 0.001, 0.01, 0.1 and 1 μB. All
  four starts ended within 0.02 of a reduced χ² of 6.04. Without limits none of them found a first step.
- "Ours" marks a limit for which no source was found.

Three more values have a physical range and are never fitted: `instrument.setup_twotheta_bank` (none today, 0 to 180°
proposed), `instrument_profile.asym_bb_limit` (0 to 180°) and `extinction.crystal_radius` (0 mm or more).

## Structure

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `cell.` `length_a`, `length_b`, `length_c` | Å | 0 to 99 | above 0, to 99 | 0.9 v to 1.1 v | 0.005 v | max(1.5, 0.995 v − 0.05) to 1.005 v + 0.05 in each step | 2.87 to 20.8 | The range is for the whole fit, TOPAS's for one step. The step is its 0.5 %, without the 0.05 Å it adds, which is another 1 % of a short axis. The trial used 0.2 % |
| `cell.` `angle_alpha`, `angle_beta`, `angle_gamma` | ° | 0 to 180 | between 0 and 180 | v ± 10 | 0.2 | v ± 0.2 in each step | 103 | The step is TOPAS's; the range is about as wide for the peaks as 10 % of a length |
| `atom_site.` `fract_x`, `fract_y`, `fract_z` | 1 | none | none | none | 1 Å | v ± 1 Å in each step | −0.0839 to 0.991 | No wall at 0 and 1: the limit is around the present value, as in TOPAS, and the end is brought back into the cell (rule 9): the owner's. The trial used 0.02 of the cell |
| `atom_site.` `occupancy` | 1 | 0 to 1 | 0 to 1 | −0.5 to 1.5 | 0.5 | 0 to 2 v + 1 | 0.918 to 1.02 | An end a little outside shows that the scale or the element is wrong, and keeps the s.u. of a full site (the owner). TOPAS's upper limit is 3 for a full site |
| `atom_site.` `adp_iso` | Å² | 0 to 10 | B: 0 to 10; U: 0 to 0.127 | B: −1 to 20; U: −0.0127 to 0.253 | B: 0.5; U: 0.0063 | B: max(−10, v − 10) to min(20, v + 10) | −0.376 to 2.57 | −1 is the owner's: −10 lets a wrong atom hide. 20 is TOPAS's; hot samples reach 8 to 15. U = B / 8π²; today a U up to 10 Å² is accepted, which is a B of 790 |
| `atom_site_aniso.` `adp_11`, `adp_22`, `adp_33` | Å² | 0 or more | as adp_iso; β converted with the cell | as adp_iso | as adp_iso | U: v/2 − 0.05 to 2 v + 0.05 in each step | 0.000667 to 2.57 | One rule for a mean and for its parts; TOPAS's −0.05 is a B of −4 |
| `atom_site_aniso.` `adp_12`, `adp_13`, `adp_23` | Å² | none | B: ±10; U: ±0.127 | B: ±20; U: ±0.253 | B: 0.5; U: 0.0063 | U: v/2 − 0.025 to 2 v + 0.025 in each step | −0.164 to 0.0123 | A mixed part is never larger than the larger of its two diagonal parts in an ellipsoid |
| `atom_site_moment.` `crystalaxis_x`, `crystalaxis_y`, `crystalaxis_z` | μB | −12 to 12 | −12 to 12 | −12 to 12 | 2 | – | −0.8 to 3.56 | The largest ordered moments measured are 10 to 10.6 μB (Dy, Ho); the sign is a direction. 2 μB was used in the trial. The limit of the ion, where known, is stricter and stays |
| `atom_site_moment.` `spherical_modulus` | μB | 0 or more | 0 to 12 | −12 to 12 | 2 | – | – | As the components. A negative size is the opposite direction (rule 9) |
| `atom_site_moment.` `spherical_polar`, `spherical_azimuthal` | ° | 0 to 180; none | 0 to 180; 0 to 360 | v ± 180 | 30 | v ± 180 (rotation) | – | Half a turn reaches every direction; 30° keeps the slope valid (1 − cos 30° = 0.13) |
| `magnetic_form_factor.` `j2_coefficient`, `j4_coefficient`, `j6_coefficient` | 1 | none | −10 to 10 | −10 to 10 | 1 | – | 0.636 | C2 = 2/g − 1 is at most 6 (Sm³⁺, g = 2/7). Without a limit a fit took it to 1268 with a moment of 0.006 μB |

## Symmetry modes

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `iso_magneticmode.` `value` | μB | none | until the largest moment is 12 μB | as the physical range | until the largest moment changes by 2 μB | – | −24.6 to 25.4 | The amplitude is a sum over the atoms of the cell, so it can be above 12: 25 in one example with moments within the limit |
| `iso_displacivemode.` `value` | Å | none | none | none | until the largest shift changes by 1 Å | – | −0.0335 to 0.0475 | As the coordinates it moves |
| `iso_occupancymode.` `value` | 1 | none | until an occupancy is 0 or 1 | until an occupancy is −0.5 or 1.5 | until an occupancy changes by 0.5 | – | – | As the occupancies it moves |
| `iso_strainmode.` `value` | 1 | none | none | until a length changes by 10 % or an angle by 10° | until a length changes by 0.5 % or an angle by 0.2° | – | – | As the cell it moves |

## Intensities

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `linked_structure.` `scale` | 1 | none | 0 or more | 0, no upper limit | as much as adds Y | 1e-11, no upper limit | 3.86e−06 to 1.7e+04 | The scale follows the units of the data: 4e-6 to 17000 in our examples. Linear in the pattern, so only the first step from a poor start needs a limit |
| `linked_structure.` `extinction` | 1 | 0 or more | 0 or more | 0 to 1000 | 2 v + 1 | – | 5.65 to 14.5 | About 70 times the largest value of our examples; larger ones change the pattern no more. Ours, no source found |
| `extracted_intensity.` `f_squared` | 1 | 0 or more | 0 or more | 0, no upper limit | as much as adds Y | 1e-11, no upper limit | 0 to 9.78e+04 | A squared amplitude is not negative; its size follows the scale |
| `background.` `intensity` | 1 | none | none | −Y to 2 Y | Y | – | −0.124 to 8.27e+07 | Y is the highest measured intensity. A background above it is none; below 0 it is possible after a subtraction |
| `background.` `coef` | 1 | none | none | Chebyshev: ±2 Y; polynomial: ±100 Y | Chebyshev: Y; polynomial: 10 Y | – | −1.92e+03 to 2.68e+04 | A Chebyshev term reaches its coefficient; the terms of a polynomial cancel each other, so theirs are larger |

## Instrument, constant wavelength

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `instrument.` `setup_wavelength`, `setup_wavelength_2` | Å | 0 or more | above 0, to 100 | 0.9 v to 1.1 v | 0.005 v | v ± 0.01 in each step, 0.01 to 100 | 1.62 to 1.91 | As the cell, whose peaks it moves alike. TOPAS's 0.01 Å is 5 % of a wavelength of 0.2 Å |
| `instrument.` `setup_wavelength_2_to_1_ratio` | 1 | 0 to 1 | 0 to 1 | 0 to 1 | 0.1 | 1e-5 to 2 v + 0.1 | 0.5 | A hard limit of the model; Kα₂ / Kα₁ is near 0.5 |
| `instrument.` `setup_polarization_coefficient` | 1 | 0 to 1 | 0 to 1 | 0 to 1 | 0.2 | – | – | A hard limit of the model |
| `instrument.` `setup_monochromator_twotheta` | ° | 0 to 180 | 0 to 180 | 0 to 180 | 5 | – | – | A hard limit of the model |
| `instrument.` `calib_twotheta_offset` | ° | none | −5 to 5 | −5 to 5 | 0.2 | – | −0.215 to 0.62 | At most 0.62° in our examples. The trial used 0.1°, about a peak width |
| `instrument.` `calib_sample_displacement`, `calib_sample_transparency` | ° | none | −5 to 5 | −1 to 1 | 0.1 | – | 0.024 to 0.0833 | A sample 1 mm off on a circle of 200 mm shifts a peak by 0.57°; RietX limits the displacement to ±1 mm |

## Peak shape, constant wavelength

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `instrument_profile.` `broad_gauss_u`, `broad_gauss_v`, `broad_gauss_w` | °² | none | none | −25 to 25 | 2 |v| + (5 h)² | widths to 5°; 2 v + 20 h in each step | −4.56 to 6.32 | h is the distance of two data points. 25 is a width of 5° squared. One term may be negative; the width must be real in the fitted range, which is a limit of the model |
| `instrument_profile.` `broad_lorentz_x`, `broad_lorentz_y`, `broad_lorentz_z` | ° | none | none | −5 to 5 | 2 |v| + 5 h | 0.001 to 5; 2 v + 20 h in each step | 0.00171 to 0.0916 | As TOPAS, but a term may be negative while the width is not |
| `peak_profile.` `mixing_eta_0` | 1 | none | 0 to 1 | −0.2 to 1.2 | 0.2 | 0 to 1 | 0.0359 to 0.71 | The sum with the next term is the fraction, so one of them may be a little outside |
| `peak_profile.` `mixing_eta_1` | 1/° | none | −0.01 to 0.01 | −0.02 to 0.02 | 0.002 | – | 0.000171 to 0.00261 | 0.01 changes the fraction by 1 over 100° |
| `instrument_profile.` `asym_fcj_sl`, `asym_fcj_dl` | 1 | none | 0 to 1 | 0 to 1 | 0.05 | – | 0.00186 to 0.0788 | Half the height over the radius: 0.3 is 120 mm at 200 mm. The largest in our examples is 0.08. The profile is even in it, so a negative value is the same |
| `instrument_profile.` `asym_bb_a0`, `asym_bb_a1` | 1 | none | none | −20 to 20 | 2 | – | −1.6 to 0.486 | Empirical; twelve times the largest value of our examples. Ours, no source found |
| `instrument_profile.` `asym_bb_b0`, `asym_bb_b1` | 1 | none | none | −2 to 2 | 0.2 | – | −0.0553 to 0.0264 | As above; 36 times the largest value |

## Sample, constant wavelength

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `absorption.` `mu_r` | 1 | 0 or more | 0 to 20 | 0 to 20 | 1 | – | 0.9 | Above 10 a cylinder lets through less than 1e-4 along most paths. Ours |
| `surface_roughness.` `suortti_a` | 1 | none | 0 to 1 | 0 to 1 | 0.2 | – | – | A limit of the model; RietX has the same |
| `surface_roughness.` `suortti_b` | 1 | none | 0 to 20 | 0 to 20 | 1 | – | – | The range the engine documents; RietX stops at 5 |
| `surface_roughness.` `pitschke_a` | 1 | none | 0 to 1 | 0 to 1 | 0.1 | – | 0.168 to 0.168 | A limit of the model |
| `surface_roughness.` `pitschke_b` | 1 | none | 0 to 1 | 0 to 1 | 0.1 | – | 0.115 to 0.115 | 0.3 is the estimate of the model’s authors for real powders; RietX stops there, we at three times as much |
| `preferred_orientation.` `march_r` | 1 | 0 or more | above 0, to 20 | 0.05 to 20 | 0.3 v | – | 1.04 | 1 is no texture. 0.05 and 20 are the same strength of plates and of needles |
| `preferred_orientation.` `march_random_fract` | 1 | 0 to 1 | 0 to 1 | 0 to 1 | 0.2 | – | – | A hard limit of the model |

## Instrument, time of flight

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `instrument.` `calib_d_to_tof_offset`, `calib_d_to_tof_thermal_offset` | µs | none | none | v ± 500 | 20 | – | −56.3 to 406 | Time offsets in our examples are −56 to 407 µs; 20 µs is about a peak width at short times |
| `instrument.` `calib_d_to_tof_linear`, `calib_d_to_tof_thermal_linear` | µs/Å | none | above 0 | 0.95 v to 1.05 v | 0.002 v | – | 4.68e+03 to 2.08e+04 | As the cell, whose peaks it moves alike |
| `instrument.` `calib_d_to_tof_quadratic` | µs/Å² | none | none | v ± 50 | 2 | – | −2.03 to 1.76 | −2.1 to 1.9 in our examples; 2 µs at 1 Å is less than a peak width |
| `instrument.` `calib_d_to_tof_reciprocal`, `calib_d_to_tof_thermal_reciprocal` | µs Å | none | none | v ± 500 | 20 | – | – | As the offset, at 1 Å |
| `instrument.` `calib_crossover_position` | 1/Å | none | 0 or more | 0 to 10 | 0.1 | – | – | 1/d of the change between two moderator spectra; d below 0.1 Å is not measured |
| `instrument.` `calib_crossover_width` | Å | none | 0 or more | 0 to 100 | |v| + 0.1 | – | – | At 100 the change is a sharp edge. Ours, no source found |

## Peak shape, time of flight

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `instrument_profile.` `rise_alpha_0`, `rise_alpha_1`, `decay_beta_0`, `decay_beta_1` | 1/µs, Å/µs, 1/µs, Å⁴/µs; Ikeda-Carpenter: µs, µs/Å | none | none | −10 to 10; Ikeda-Carpenter: 0 to 500 | |v| + 0.01; Ikeda-Carpenter: |v| + 1 | – | −0.194 to 0.256 | A rate of 10 per µs is a time of 0.1 µs, far below a data point. A term may be negative while the rate is not |
| `instrument_profile.` `rise_time_epithermal_0`, `rise_time_epithermal_1`, `rise_time_thermal_0`, `rise_time_thermal_1`, `decay_time_epithermal_0`, `decay_time_epithermal_1`, `decay_time_thermal_0`, `decay_time_thermal_1` | µs, µs/Å, µs Å | none | none | −500 to 500 | |v| + 1 | – | – | Times of a moderator are up to some hundred µs; a term may be negative while the time is not |
| `instrument_profile.` `broad_gauss_sigma_0`, `broad_gauss_sigma_1`, `broad_gauss_sigma_2` | µs², µs²/Å², µs²/Å⁴ | none | none | ± (10 |v| + 10⁴) | 2 |v| + (5 h)² | 2 v + 20 h in each step, for a width | −5.38e+04 to 4.62e+04 | As constant wavelength. 10⁴ is a width of 100 µs squared; the scale of the terms differs by 10⁸ between instruments, so the range follows the start |
| `instrument_profile.` `broad_lorentz_gamma_0`, `broad_lorentz_gamma_1`, `broad_lorentz_gamma_2` | µs, µs/Å, µs/Å² | none | none | ± (10 |v| + 100) | 2 |v| + 5 h | 2 v + 20 h in each step | 1.68 to 551 | As above, for a width |
| `instrument_profile.` `storage_kappa` | meV | none | 0 or more | 0 to 1000 | |v| + 10 | – | – | 75 meV in our example. From about 1000 the fraction it sets no longer changes at thermal wavelengths |
| `absorption.` `abscor1` | 1/Å | none | 0 or more | −0.1 to 5 | 0.1 | – | −0.004 to 0.32 | μR at 1 Å, 0.0003 to 0.32 in our examples. A little below 0 shows that another correction is missing |
| `special_reflection.` `broad_gauss_sigma_0` | µs² | none | none | ± (10 |v| + 10⁴) | 2 |v| + (5 h)² | – | – | As the term it adds to |
| `special_reflection.` `broad_lorentz_gamma_0` | µs | none | none | ± (10 |v| + 100) | 2 |v| + 5 h | – | – | As the term it adds to |
| `special_reflection.` `calib_d_to_tof_offset` | µs | none | none | v ± 500 | 20 | – | – | As the offset it adds to |

## Corrections to an instrument file

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `peak_correction.` `rise_alpha_0`, `rise_alpha_1`, `decay_beta_0`, `decay_beta_1`, `broad_gauss_sigma_0`, `broad_gauss_sigma_1`, `broad_gauss_sigma_2`, `broad_lorentz_gamma_0`, `broad_lorentz_gamma_1`, `broad_lorentz_gamma_2`, `broad_gauss_u`, `broad_gauss_v`, `broad_gauss_w`, `broad_lorentz_x`, `broad_lorentz_y`, `rise_time_epithermal_0`, `decay_time_epithermal_0`, `rise_time_epithermal_1`, `decay_time_epithermal_1`, `rise_time_thermal_0`, `decay_time_thermal_0`, `rise_time_thermal_1`, `decay_time_thermal_1` | of its term | none | none | the range of its term, for the sum of both | the step of its term, with v the sum | – | – | The pattern sees only the sum of the value in the file and its correction |
| `instrument_correction.` `calib_d_to_tof_linear`, `calib_d_to_tof_quadratic`, `calib_d_to_tof_thermal_offset`, `calib_d_to_tof_thermal_linear`, `calib_d_to_tof_thermal_reciprocal`, `calib_crossover_position`, `calib_crossover_width` | of its term | none | none | the range of its term, for the sum of both | the step of its term, with v the sum | – | – | As above |

## Single crystal

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `extinction.` `domain_radius` | µm | 0 or more | 0 or more | 0 to 10⁴ | 2 v + 1 | – | 2.89 to 16.5 | A domain is not larger than the crystal, here 10 mm. 3 to 17 µm in our examples |
| `extinction.` `mosaic_spread` | 1/rad | 0 or more | 0 or more | 0 to 10⁷ | 2 v + 100 | – | 2.73e+03 | 10⁷ is a spread of 0.02 seconds of arc, sharper than perfect silicon reflects. Up to 10⁵ in our examples |
| `extinction.` `coefficient` | 1 | 0 or more | 0 or more | 0 to 1000 | 2 v + 0.1 | – | – | Larson’s x, as EXTI in SHELXL, in practice below 100. Ours, no source found |
| `extinction.` `coefficient_11`, `coefficient_22`, `coefficient_33`, `coefficient_12`, `coefficient_13`, `coefficient_23` | 1 | none | none | −1000 to 1000 | 2 |v| + 0.1 | – | 0.00762 to 1.35 | As the isotropic one; the sum must not be negative. Up to 1.4 in our examples |

## Microstructure

| Parameter | Unit | Physical today | Physical proposed | Fit range | Largest step | TOPAS | Ends in our examples | Why |
|---|---|---|---|---|---|---|---|---|
| `microstructure_shape.` `length_1`, `length_2`, `length_3` | nm | 0 or more | above 0 | 0.3 to 10 000 | v | 0.3 to 10 000 (macro CS_L) | – | TOPAS's: one unit cell, and the size that no longer broadens a peak |
| `microstructure_shape.` `angle_1`, `angle_2`, `angle_3` | ° | none | none | v ± 180 | 30 | v ± 180 (rotation) | – | TOPAS's range; the step as for a moment's angle |
| `microstructure_shape.` `size_tau` | 1 | 1 or more | 1 to the largest of the shape | 1 to the largest of the shape | 0.2 | – | – | A hard limit of the model |
| `microstructure.` `size_mixing`, `strain_mixing` | 1 | 0 to 1 | 0 to 1 | 0 to 1 | 0.2 | 0 to 1 | – | A hard limit of the model, and TOPAS’s |
| `microstructure.` `size_gauss`, `strain_gauss` | as W; as σ² | none | 0 or more | 0 to 25 °²; 0 to 10 v + 10⁴ | as the Gaussian terms | as the widths | 0.0388 to 0.0389 | A sample only broadens a peak |
| `microstructure.` `size_lorentz`, `strain_lorentz` | as Y; as γ | none | 0 or more | 0 to 5 °; 0 to 10 v + 100 | as the Lorentzian terms | as the widths | 0.0317 to 0.158 | A sample only broadens a peak |
| `microstructure_size_coefficient.` `value` | 1/Å, 1/Å³ | none | none | ± 0.33 | 2 |v| + 0.001 | 2 |v| + 0.1 in each step | – | 0.33 per Å is a size of 0.3 nm. The step from 0 is that of a 100 nm crystal; TOPAS’s does not know the unit |
| `microstructure_strain_coefficient.` `value` | Å⁻⁴ | none | none | ± 10⁻⁴ | 2 |v| + 10⁻⁸ | 2 |v| + 0.1 in each step | 5.65e−11 to 1.17e−08 | Largest in our examples 1.2e-8; TOPAS’s 0.1 would be a strain of more than 10 % |
## Sources

1. A. A. Coelho, *TOPAS and TOPAS-Academic Technical Reference*, version 8, section 2.18, Table 2-1,
   <https://topas-academic.com/technical_reference.pdf>; the same table is Table 3-1 of the
   [TOPAS wiki](https://topas.awh.durham.ac.uk/doku.php?id=manual_part_1).
2. RietX, <https://github.com/yue-here/rietx>, `schemas/instrument.py` and its notes on bounds: displacement, roughness,
   hot samples.
3. H. Pitschke, H. Hermann and N. Mattern, *Powder Diffraction* 8 (1993) 74: the estimate of 0.3.
