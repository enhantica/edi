---
title: Examples
description: >-
  Complete projects to fit or calculate from the command line, open in the app, or work through in a tutorial.
---

# Examples

The examples range from a calculation without data to sequential fits of whole scans. Fit a project from the command
line, open it from Examples on the app Home page, or work through its tutorial using the same files.

```bash
python -m edi fit docs/user/cli/<case>/project --dry
```

Fitted cases start the way your own measurement would, not next to their answer; each page says where a case starts
differently and why.

## Calculations without data

| example                                                                                | app title                               | tutorial                                                                                          |
| -------------------------------------------------------------------------------------- | --------------------------------------- | ------------------------------------------------------------------------------------------------- |
| [Calculation without data: La₀.₅Ba₀.₅CoO₃, HRPT](pd-neut-cwl_lbco_simulation/index.md) | La₀.₅Ba₀.₅CoO₃ [Pm-3m] · HRPT @ PSI     | [pd-neut-cwl_lbco_simulation](../tutorials/pd-neut-cwl_lbco_simulation.ipynb)                     |
| [Tb₂Ti₂O₇ on HEiDi](sc-neut-cwl_tb2ti2o7-heidi_simulation/index.md)                    | Tb₂Ti₂O₇ [Fd-3m] · HEiDi @ MLZ (FRM II) | [sc-neut-cwl_tb2ti2o7-heidi_simulation](../tutorials/sc-neut-cwl_tb2ti2o7-heidi_simulation.ipynb) |

## Constant-wavelength neutron

| example                                                                                           | app title                                    | tutorial                                                                          |
| ------------------------------------------------------------------------------------------------- | -------------------------------------------- | --------------------------------------------------------------------------------- |
| [Rietveld fit: La₀.₅Ba₀.₅CoO₃, HRPT](pd-neut-cwl_lbco-hrpt/index.md)                              | La₀.₅Ba₀.₅CoO₃ [Pm-3m] · HRPT @ PSI          | [pd-neut-cwl_lbco-hrpt](../tutorials/pd-neut-cwl_lbco-hrpt.ipynb)                 |
| [Rietveld fit: herbertsmithite, HRPT](pd-neut-cwl_hs-hrpt/index.md)                               | ZnCu₃(OD)₆Cl₂ [R-3m] · HRPT @ PSI            | [pd-neut-cwl_hs-hrpt](../tutorials/pd-neut-cwl_hs-hrpt.ipynb)                     |
| [Rietveld fit: Co₂SiO₄, D20](pd-neut-cwl_cosio-d20/index.md)                                      | Co₂SiO₄ [Pnma] · D20 @ ILL                   | [pd-neut-cwl_cosio-d20](../tutorials/pd-neut-cwl_cosio-d20.ipynb)                 |
| [Magnetic structure: Co₂SiO₄, D20, 2.3 K](pd-neut-cwl_cosio-d20_2k/index.md)                      | Co₂SiO₄ [Pnma.1] · D20 @ ILL                 | [pd-neut-cwl_cosio-d20_2k](../tutorials/pd-neut-cwl_cosio-d20_2k.ipynb)           |
| [Type IV magnetic structure: NiO, D20, simulated pattern](pd-neut-cwl_nio-d20_synthetic/index.md) | NiO [C_c2/c] · D20 @ ILL, simulated          | [pd-neut-cwl_nio-d20_synthetic](../tutorials/pd-neut-cwl_nio-d20_synthetic.ipynb) |
| [Magnetic structure with two propagation vectors: CeB₆, D20](pd-neut-cwl_ceb6-d20/index.md)       | CeB₆ [P_abam] · D20 @ ILL                    | [pd-neut-cwl_ceb6-d20](../tutorials/pd-neut-cwl_ceb6-d20.ipynb)                   |
| [Magnetic symmetry-mode fit: Ho₂BaNiO₅, D1B](pd-neut-cwl_ho2banio5-d1b/index.md)                  | Ho₂BaNiO₅ [P_a2_1/c] · D1B @ ILL             | [pd-neut-cwl_ho2banio5-d1b](../tutorials/pd-neut-cwl_ho2banio5-d1b.ipynb)         |
| [Rietveld fit: LiNiO₂, ECHIDNA](pd-neut-cwl_lmo-echidna/index.md)                                 | LiNiO₂ [R-3m] · ECHIDNA @ ANSTO              | [pd-neut-cwl_lmo-echidna](../tutorials/pd-neut-cwl_lmo-echidna.ipynb)             |
| [Rietveld fit: Y₂O₃, SPODI](pd-neut-cwl_y2o3-spodi/index.md)                                      | Y₂O₃ [Ia-3] · SPODI @ FRM II                 | [pd-neut-cwl_y2o3-spodi](../tutorials/pd-neut-cwl_y2o3-spodi.ipynb)               |
| [Two-phase fit: YAlO₃ and Al₂O₃, SPODI](pd-neut-cwl_yalo3-al2o3-spodi/index.md)                   | YAlO₃ [Pbnm] / Al₂O₃ [R-3c] · SPODI @ FRM II | [pd-neut-cwl_yalo3-al2o3-spodi](../tutorials/pd-neut-cwl_yalo3-al2o3-spodi.ipynb) |

## Time-of-flight neutron

| example                                                                               | app title                                                    | tutorial                                                                                    |
| ------------------------------------------------------------------------------------- | ------------------------------------------------------------ | ------------------------------------------------------------------------------------------- |
| [Rietveld fit: Si, SEPD](pd-neut-tof_si-sepd/index.md)                                | Silicon [Fd-3m] · SEPD @ Argonne                             | [pd-neut-tof_si-sepd](../tutorials/pd-neut-tof_si-sepd.ipynb)                               |
| [Rietveld fit: CeCoAl₃, POLARIS](pd-neut-tof_cecoal-polaris/index.md)                 | CeCoAl₃ [Pmma] · POLARIS @ ISIS                              | [pd-neut-tof_cecoal-polaris](../tutorials/pd-neut-tof_cecoal-polaris.ipynb)                 |
| [Calibration fit: CeO₂, PEARL](pd-neut-tof_ceo2-pearl/index.md)                       | CeO₂ [Fm-3m] · PEARL @ ISIS                                  | [pd-neut-tof_ceo2-pearl](../tutorials/pd-neut-tof_ceo2-pearl.ipynb)                         |
| [Two-phase fit: La₀.₅Ba₀.₅CoO₃ and Si, McStas](pd-neut-tof_lbco-si-mcstas/index.md)   | La₀.₅Ba₀.₅CoO₃ [Pm-3m] / Silicon [Fd-3m] · McStas simulation | [pd-neut-tof_lbco-si-mcstas](../tutorials/pd-neut-tof_lbco-si-mcstas.ipynb)                 |
| [Joint fit: Na₂Ca₃Al₂F₁₄, WISH](pd-neut-tof_ncaf-wish/index.md)                       | Na₂Ca₃Al₂F₁₄ [I2₁3] · WISH @ ISIS                            | [pd-neut-tof_ncaf-wish](../tutorials/pd-neut-tof_ncaf-wish.ipynb)                           |
| [Symmetry modes: Ho₂BaCuO₅, WISH, four banks](pd-neut-tof_ho2bacuo5-wish/index.md)    | Ho₂BaCuO₅ [P2₁'/c] / Ho₂O₃ [Ia-3] · WISH @ ISIS              | [pd-neut-tof_ho2bacuo5-wish](../tutorials/pd-neut-tof_ho2bacuo5-wish.ipynb)                 |
| [Joint fit: ferrite and austenite, BEER](pd-neut-tof_ferrite-austenite-beer/index.md) | Ferrite [Im-3m] / Austenite [Fm-3m] · BEER @ ESS             | [pd-neut-tof_ferrite-austenite-beer](../tutorials/pd-neut-tof_ferrite-austenite-beer.ipynb) |

## X-ray

| example                                                                          | app title                                             | tutorial                                                              |
| -------------------------------------------------------------------------------- | ----------------------------------------------------- | --------------------------------------------------------------------- |
| [Rietveld fit: PbSO₄, laboratory X-ray](pd-xray-cwl_pbso4-lab/index.md)          | PbSO₄ [Pnma] · Laboratory X-ray                       | [pd-xray-cwl_pbso4-lab](../tutorials/pd-xray-cwl_pbso4-lab.ipynb)     |
| [Rietveld fit: high-entropy perovskite, P02.1](pd-xray-cwl_lam7o3-p021/index.md) | La(Ti,Cr,Mn,Fe,Co,Ni,Cu)O₃ [Pnma] · P02.1 @ PETRA III | [pd-xray-cwl_lam7o3-p021](../tutorials/pd-xray-cwl_lam7o3-p021.ipynb) |

## Neutron and X-ray joint

| example                                                                        | app title                                     | tutorial                                                                            |
| ------------------------------------------------------------------------------ | --------------------------------------------- | ----------------------------------------------------------------------------------- |
| [Joint fit: PbSO₄, neutron and X-ray](pd-neut-xray-cwl_pbso4-d1a-lab/index.md) | PbSO₄ [Pnma] · D1A @ ILL and laboratory X-ray | [pd-neut-xray-cwl_pbso4-d1a-lab](../tutorials/pd-neut-xray-cwl_pbso4-d1a-lab.ipynb) |

[Joint refinement of SrCo₂Fe₁₆O₂₇](pd-neut-tof-xray-cwl_srco2fe16o27-superhrpd/index.md)
builds the project from the SuperHRPD and synchrotron patterns in the published supplement.

## Scans

| example                                                                                           | app title                                                 | tutorial                                                                              |
| ------------------------------------------------------------------------------------------------- | --------------------------------------------------------- | ------------------------------------------------------------------------------------- |
| [Sequential magnetic fit: Co₂SiO₄, D20 scan from 2.3 K](pd-neut-cwl_cosio-d20_scan-213f/index.md) | Co₂SiO₄ [Pnma.1] · D20 @ ILL                              | [pd-neut-cwl_cosio-d20_scan-213f](../tutorials/pd-neut-cwl_cosio-d20_scan-213f.ipynb) |
| [Sequential fit: LATP, BM01](pd-xray-cwl_latp-bm01_scan/index.md)                                 | LATP [R-3c] / AlPO₄ [C222₁] / AlPO₄ [P6₃mc] · BM01 @ ESRF | [pd-xray-cwl_latp-bm01_scan](../tutorials/pd-xray-cwl_latp-bm01_scan.ipynb)           |

## Single crystal

| example                                                                    | app title                                                      | tutorial                                                                    |
| -------------------------------------------------------------------------- | -------------------------------------------------------------- | --------------------------------------------------------------------------- |
| [Single-crystal fit: Tb₂Ti₂O₇, HEiDi](sc-neut-cwl_tb2ti2o7-heidi/index.md) | Tb₂Ti₂O₇ [Fd-3m] · HEiDi @ MLZ (FRM II)                        | [sc-neut-cwl_tb2ti2o7-heidi](../tutorials/sc-neut-cwl_tb2ti2o7-heidi.ipynb) |
| [Single-crystal fit: Pr₂NiO₄, 5C2](sc-neut-cwl_pr2nio4-5c2/index.md)       | Pr₂NiO₄ [Fmmm] · 5C2 @ LLB                                     | [sc-neut-cwl_pr2nio4-5c2](../tutorials/sc-neut-cwl_pr2nio4-5c2.ipynb)       |
| [Single-crystal fit: taurine, SENJU](sc-neut-tof_taurine-senju/index.md)   | Taurine [P2₁/c] · SENJU @ J-PARC                               | [sc-neut-tof_taurine-senju](../tutorials/sc-neut-tof_taurine-senju.ipynb)   |
| [Co₂SiO₄ on HEiDi](sc-neut-cwl_cosio-heidi/index.md)                       | Co₂SiO₄ [Pnma] at 300 K, 55 K and 2.5 K · HEiDi @ MLZ (FRM II) | [sc-neut-cwl_cosio-heidi](../tutorials/sc-neut-cwl_cosio-heidi.ipynb)       |

The other folders under `docs/user/cli/` are test projects: the checks fit them on every change, and each has a `README.md` saying what it tests.
