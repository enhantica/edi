---
title: Verification
---

# Verification

These pages compare edi calculations with reference calculations from
**FullProf**, an independent program — and, for the Bérar-Baldinozzi
asymmetry, with **cryspy**, whose coefficient convention crysta adopts,
and, for SrCo2Fe16O27, with the **TOPAS** profiles released with its paper.
Each page focuses on one experiment type or one additional model term.
Every expected value the pages assert against is loaded at run time from
the committed references under `fullprof/`, `cryspy/` and `topas/` or
beside the example they belong to; none is produced by edi or crysta.

## Powder, Neutron, Constant Wavelength

### Co2SiO4 structure

- [pd-neut-cwl CoSiO Biso tied](pd-neut-cwl_cosio-d20_biso-tied.ipynb) –
  **TCH pseudo-Voigt** profile on the D20 pattern at 497 K, first as FullProf's
  converged fit with every parameter fixed, then fitted from FullProf's
  start with the **constraint** `biso_Co2 = biso_Co1` (FullProf ties the two
  with a shared codeword): both Biso come out equal and within five combined
  standard uncertainties of FullProf's.

### CeB6, two propagation vectors

- [pd-neut-cwl CeB6 two k](pd-neut-cwl_CeB6_two-k.ipynb) – a **magnetic
  structure with two propagation vectors** fitted to a D20 difference
  pattern. The two cerium moments and the peak mixing come out within
  FullProf's standard uncertainties, and Rwp within 5 % of FullProf's.

### LaB6 structure

- [pd-neut-cwl LaB6 basic](pd-neut-cwl_LaB6_basic.ipynb) –
  **TCH pseudo-Voigt** profile, natural boron, no correction models
  (FullProf "Npr=7" baseline).
- [pd-neut-cwl LaB6 11B](pd-neut-cwl_LaB6_11B.ipynb) – the baseline
  pattern with the **11B isotope** (b_c = 6.65 fm from the `.pcr`'s
  additional scattering factors) instead of natural boron.
- [pd-neut-cwl LaB6 absorption](pd-neut-cwl_LaB6_absorption.ipynb) – the
  baseline pattern with the **Debye-Scherrer cylindrical absorption**
  correction (Hewat, μR = 0.7) enabled — including the per-reflection vs
  pointwise application comparison, both held against FullProf.
- [pd-neut-cwl LaB6 FCJ asymmetry](pd-neut-cwl_LaB6_fcj-asymmetry.ipynb) –
  **TCH pseudo-Voigt ⊗ Finger-Cox-Jephcoat axial-divergence asymmetry**
  (`cwl_tch_pseudo_voigt_fcj`, S/L = D/L = 0.08).

### LBCO structure

- [pd-neut-cwl LBCO basic](pd-neut-cwl_LBCO_basic.ipynb) –
  **TCH pseudo-Voigt** profile with mixed La/Ba site occupancies and no
  correction models.
- [pd-neut-cwl LBCO preferred orientation](pd-neut-cwl_LBCO_preferred-orientation.ipynb)
  – the basic pattern with **March–Dollase preferred orientation**
  (r = 1.2, random fraction 0.3, axis [0 0 1]) at FullProf's own scale,
  nothing fitted — and the uncorrected pattern held outside the pins.

### PbSO4 structure

- [pd-neut-cwl PbSO4 basic](pd-neut-cwl_PbSO4_basic.ipynb) –
  **TCH pseudo-Voigt** profile on the **orthorhombic Pnma** cell (all
  three cell edges independent — the corpus's first non-cubic CW
  page), no correction models.
- [pd-neut-cwl PbSO4 Bérar-Baldinozzi asymmetry](pd-neut-cwl_PbSO4_beba-asymmetry.ipynb)
  – **pseudo-Voigt × Bérar-Baldinozzi asymmetry** (FullProf's Npr 5), its
  widths, mixing and coefficients fitted to FullProf's TCH profile at one
  180° limit angle. Since 2026-10-05 it no longer uses diffraction-lib's
  model, so it no longer counts toward parity.

### YAlO3 and Al2O3, two phases

- [pd-neut-cwl YAP multiphase](pd-neut-cwl_YAP_multiphase.ipynb) – **two
  phases summed** in one pattern, YAlO3 and corundum (`R -3 c`), with the
  **pseudo-Voigt × Bérar-Baldinozzi asymmetry** (FullProf's Npr 5) shared by
  both, against the owner's FullProf project at its own parameters.

### Y2O3 structure

- [pd-neut-cwl Y2O3 isotropic ADPs](pd-neut-cwl_Y2O3_isotropic-adp.ipynb)
  – pure-Gaussian **TCH pseudo-Voigt** profile with isotropic ADPs and
  excluded regions.

## Powder, X-ray, Constant Wavelength

### LiF structure

- [pd-xray-cwl LiF single](pd-xray-cwl_LiF_single.ipynb) – Cu Kα₁
  **TCH pseudo-Voigt** baseline with no polarization or absorption, the scattering
  sources declared as FullProf-comparable (`it1992` f₀, `sasaki1989`
  dispersion).
- [pd-xray-cwl LiF single polarization](pd-xray-cwl_LiF_single_polarization.ipynb)
  – the same pattern with the monochromator **polarization** factor
  (`setup_polarization_coefficient` 0.5, `setup_monochromator_twotheta` 26.565°;
  FullProf `Rpolarz`, `Cthm` 0.8).
- [pd-xray-cwl LiF single absorption](pd-xray-cwl_LiF_single_absorption.ipynb)
  – the same pattern with the Hewat cylinder **absorption** correction
  (`cylinder-hewat`, `mu_r` 0.9; FullProf `muR`), applied per reflection.
- [pd-xray-cwl LiF doublet](pd-xray-cwl_LiF_doublet.ipynb) – the same pattern with the
  Cu **Kα doublet** (`setup_wavelength_2` 1.5444 Å, `setup_wavelength_2_to_1_ratio` 0.5;
  FullProf `Lambda2`, `Ratio`).

### PbSO4 structure

- [pd-xray-cwl PbSO4 round robin](pd-xray-cwl_PbSO4_round-robin.ipynb) – the X-ray round-robin
  pattern with the Cu Kα doublet, monochromator polarization and **Bérar–Baldinozzi** asymmetry;
  the pseudo-Voigt's widths, mixing and asymmetry are fitted to FullProf's TCH profile, so the
  bounds are regression pins and the page does not count toward diffraction-lib parity.

## Powder, Neutron, Time-Of-Flight

### Diamond structure

- [pd-neut-tof diamond DREAM](pd-neut-tof_diamond_dream.ipynb) –
  **Jorgensen (back-to-back exponentials ⊗ Gaussian)** profile against a
  FullProf reference fitted to McStas-simulated DREAM (ESS) data, with a
  90° bank, a linear `d_to_tof` calibration and excluded regions.

### Fe structure

- [pd-neut-tof Fe pseudo-Voigt](pd-neut-tof_Fe_pseudo-voigt.ipynb) –
  the **non-convoluted pseudo-Voigt** profile (`tof_pseudo_voigt`,
  FullProf "Npr=7"), no back-to-back exponentials.

### Ferrite and austenite, two phases

- [pd-neut-tof ferrite and austenite, BEER joint](pd-neut-tof_ferrite-austenite_beer_joint.ipynb) –
  **two phases summed** in each of two banks, calculated and fitted jointly, one B iso shared by
  both Fe sites as in the owner's FullProf project.

### Ho2BaCuO5 and Ho2O3, symmetry modes

- [pd-neut-tof Ho2BaCuO5 symmetry modes](pd-neut-tof_Ho2BaCuO5_symmetry-modes.ipynb)
  – four WISH bank pairs fitted together, with **displacive and magnetic
  symmetry modes** and FullProf's 248 free parameters. Every magnetic mode
  amplitude comes out within FullProf's standard uncertainty.

### NCAF structure

- [pd-neut-tof NCAF Jorgensen-Von Dreele (Gaussian)](pd-neut-tof_NCAF_jorgensen-von-dreele.ipynb)
  – **Jorgensen-Von Dreele (back-to-back exponentials ⊗ pseudo-Voigt)**
  profile with the Lorentzian terms (γ₀, γ₁, γ₂) forced to zero, i.e.
  the Gaussian case (FullProf "Npr=9").

### Si structure

- [pd-neut-tof Si Jorgensen](pd-neut-tof_Si_jorgensen.ipynb) –
  **Jorgensen (back-to-back exponentials ⊗ Gaussian)** profile (FullProf
  "Npr=9", Gaussian limit).
- [pd-neut-tof Si Jorgensen-Von Dreele](pd-neut-tof_Si_jorgensen-von-dreele.ipynb)
  – **Jorgensen-Von Dreele (back-to-back exponentials ⊗ pseudo-Voigt)**
  profile with Lorentzian terms (FullProf "Npr=9").
- [pd-neut-tof Si Jorgensen-Von Dreele + size/strain](pd-neut-tof_Si_jorgensen-von-dreele-size-strain.ipynb)
  – **isotropic microstructural size/strain broadening** on the
  Jorgensen-Von Dreele profile (`size_g`/`strain_g`,
  `size_l`/`strain_l`).

## Powder, Neutron And X-ray, Joint

### SrCo2Fe16O27 and CoFe2O4, two magnetic phases

- [SrCo2Fe16O27 TOPAS](pd-neut-tof-xray-cwl_SrCo2Fe16O27_topas.ipynb) –
  three SuperHRPD **time-of-flight banks** and one **synchrotron** pattern
  from a joint refinement, each compared with the released TOPAS profile on
  the same points and weights.
