# Rietveld fit: high-entropy perovskite, P02.1

The same staged fit as the Python tutorial, on the command line. The command line fits whatever the project marks free with `()` after a value, so each stage marks its parameters in the project's files with a text editor and runs `edi fit`, which writes the fitted values back into the project for the next stage.

Fit the high-entropy perovskite La(Ti,Cr,Mn,Fe,Co,Ni,Cu)O₃, seven cations on one site, to
synchrotron X-ray powder data from P02.1 at PETRA III.

It builds the catalogue case `pd-xray-cwl_lam7o3-p021` step by step: the same project the command
line fits and the app's Examples open. The seven metals sharing one site have one displacement,
held by constraints.

## Define the project

Make a folder for the project, with a folder each for its structures, experiments and analysis.

```console
mkdir -p pd-xray-cwl_lam7o3-p021/structures pd-xray-cwl_lam7o3-p021/experiments pd-xray-cwl_lam7o3-p021/analysis
```

Write `project.edi` in it with a text editor such as VS Code:

```edi
_edi.schema_version 3

_metadata.name pd-xray-cwl_lam7o3-p021
_metadata.title "La(Ti,Cr,Mn,Fe,Co,Ni,Cu)O₃ [Pnma] · P02.1 @ PETRA III"
_metadata.description "High-entropy perovskite · Seven cations on one site · Synchrotron X-ray"
_metadata.authors .
```

## Define the structure

Download the structure from EasyDiffraction's collection into `structures`. Its CIF gives the space group, the cell and the atom sites.

=== "Standalone executable"

    ```console
    edi download-data pd-xray-cwl_lam7o3-p021-lam7o3
    mv data/pd-xray-cwl_lam7o3-p021-lam7o3.edi pd-xray-cwl_lam7o3-p021/structures/lam7o3.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-xray-cwl_lam7o3-p021-lam7o3
    mv data/pd-xray-cwl_lam7o3-p021-lam7o3.edi pd-xray-cwl_lam7o3-p021/structures/lam7o3.edi
    ```

## Define the experiment

Download the experiment into `experiments`: the file declares the instrument, the peak profile, the background, the structures it links and the measured data.

=== "Standalone executable"

    ```console
    edi download-data pd-xray-cwl_lam7o3-p021-p021
    mv data/pd-xray-cwl_lam7o3-p021-p021.edi pd-xray-cwl_lam7o3-p021/experiments/p021.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-xray-cwl_lam7o3-p021-p021
    mv data/pd-xray-cwl_lam7o3-p021-p021.edi pd-xray-cwl_lam7o3-p021/experiments/p021.edi
    ```

Then write how the project is fitted in `analysis/analysis.edi`:

```edi
_minimizer.type crysta
_minimizer.descent fast_descent

_fitting_mode.type single

loop_
_alias.id
_alias.parameter_unique_name
biso_Ti lam7o3.atom_site.Ti.adp_iso
biso_Cr lam7o3.atom_site.Cr.adp_iso
biso_Mn lam7o3.atom_site.Mn.adp_iso
biso_Fe lam7o3.atom_site.Fe.adp_iso
biso_Co lam7o3.atom_site.Co.adp_iso
biso_Ni lam7o3.atom_site.Ni.adp_iso
biso_Cu lam7o3.atom_site.Cu.adp_iso
biso_O1 lam7o3.atom_site.O1.adp_iso
biso_O2 lam7o3.atom_site.O2.adp_iso

loop_
_constraint.id
_constraint.expression
1 "biso_Cr = biso_Ti"
2 "biso_Mn = biso_Ti"
3 "biso_Fe = biso_Ti"
4 "biso_Co = biso_Ti"
5 "biso_Ni = biso_Ti"
6 "biso_Cu = biso_Ti"
7 "biso_O2 = biso_O1"

_edi.schema_version 3
```

## Scale, 2θ zero and cell

The scale, the zero shift and the cell put the peaks in place and at the right height.

In `experiments/p021.edi`, add `()` after the values the stage frees:

```edi
_instrument.calib_twotheta_offset 0()
lam7o3 0.000005()
```

In `structures/lam7o3.edi`, add `()` after the values the stage frees:

```edi
_cell.length_a 5.5()
_cell.length_b 7.7()
_cell.length_c 5.5()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 5 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       60.60       246.85
      1      0.026     42.69       122.50   50.4% ↓
      2      0.038     38.20        98.09   19.9% ↓
      3      0.045     35.23        83.41   15.0% ↓
      4      0.051     34.19        78.58   5.8% ↓
      5      0.057     33.91        77.27   1.7% ↓
      6      0.064     33.81        76.83   0.6% ↓
      7      0.072     33.76        76.62   0.3% ↓
      8      0.081     33.73        76.49   0.2% ↓
      9      0.087     33.72        76.41   0.1% ↓
     10      0.096     33.70        76.35   0.1% ↓
     11      0.106     33.69        76.31   0.1% ↓
     12      0.112     33.69        76.29   
     13      0.119     33.68        76.27   
     14      0.141     33.68        76.26   
     15      0.160     33.68        76.25   
     16      0.171     33.68        76.25   
     17      0.186     33.68        76.24   
     18      0.201     33.68        76.24   
     19      0.218     33.68        76.24   
  done · converged · 19 iters · reduced χ² 76.24 · Rwp 33.68 % · 0.23 s

  refined parameters (5 free):
  name            parameter                                               start        value      s.u.   change
  2θ offset, deg  experiment.instrument.calib_twotheta_offset            0.0000      0.00178   0.00092   
  scale           experiment.linked_structures[lam7o3].scale            5.00e-6     3.596e-6  0.068e-6   28.1% ↓
  a, Å            structure.cell.length_a                                5.5000       5.4992    0.0011   
  b, Å            structure.cell.length_b                                7.7000       7.7336    0.0017   0.4% ↑
  c, Å            structure.cell.length_c                                5.5000       5.4620    0.0011   0.7% ↓

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Background

In `experiments/p021.edi`, add `()` after the values the stage frees:

```edi
2.0 2.0033379 300()
2.3 2.297792 300()
```

The same for every other row (18 more).

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 25 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       33.68        77.50
      1      0.056     10.57         7.63   90.2% ↓
      2      0.067     10.54         7.58   0.6% ↓
      3      0.077     10.53         7.58   0.1% ↓
      4      0.085     10.53         7.58   
      5      0.092     10.53         7.58   
      6      0.099     10.53         7.57   
      7      0.112     10.53         7.57   
      8      0.118     10.53         7.57   
      9      0.127     10.53         7.57   
     10      0.134     10.53         7.57   
     11      0.141     10.52         7.57   
     12      0.149     10.52         7.57   
     13      0.158     10.52         7.57   
     14      0.208     10.52         7.57   
  done · converged · 14 iters · reduced χ² 7.57 · Rwp 10.52 % · 0.23 s

  refined parameters (25 free):
  name            parameter                                               start        value      s.u.   change
  intensity       experiment.background[10].intensity                       300        467.2       7.4   55.7% ↑
  intensity       experiment.background[11].intensity                       300        360.3       6.6   20.1% ↑
  intensity       experiment.background[12].intensity                       300        353.7       5.7   17.9% ↑
  intensity       experiment.background[14.7].intensity                     300        298.1       6.5   0.6% ↓
  intensity       experiment.background[15.0].intensity                     300          272        16   9.4% ↓
  intensity       experiment.background[2.0].intensity                      300          582        24   94.0% ↑
  intensity       experiment.background[2.3].intensity                      300          687        18   128.8% ↑
  intensity       experiment.background[2.7].intensity                      300          949        21   216.3% ↑
  intensity       experiment.background[2.9].intensity                      300          986        31   228.7% ↑
  intensity       experiment.background[3.0].intensity                      300      1.010e3   0.034e3   236.5% ↑
  intensity       experiment.background[3.1].intensity                      300          906        19   201.9% ↑
  intensity       experiment.background[3.7].intensity                      300          609        14   102.9% ↑
  intensity       experiment.background[4.1].intensity                      300          547        18   82.4% ↑
  intensity       experiment.background[4.3].intensity                      300          690        32   130.1% ↑
  intensity       experiment.background[4.4].intensity                      300          703        31   134.3% ↑
  intensity       experiment.background[4.5].intensity                      300          486        18   61.9% ↑
  intensity       experiment.background[4.9].intensity                      300          465        15   55.1% ↑
  intensity       experiment.background[5.1].intensity                      300        445.9       7.9   48.6% ↑
  intensity       experiment.background[7].intensity                        300        439.1       7.3   46.4% ↑
  intensity       experiment.background[8].intensity                        300        448.3       7.6   49.4% ↑
  2θ offset, deg  experiment.instrument.calib_twotheta_offset            0.0018      0.00134   0.00033   25.0% ↓
  scale           experiment.linked_structures[lam7o3].scale            3.60e-6     3.238e-6  0.023e-6   10.0% ↓
  a, Å            structure.cell.length_a                                5.4992      5.49643   0.00039   0.1% ↓
  b, Å            structure.cell.length_b                                7.7336      7.73507   0.00058   
  c, Å            structure.cell.length_c                                5.4620      5.46172   0.00038   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Peak widths

The Gaussian widths and the Lorentzian X.

In `experiments/p021.edi`, add `()` after the values the stage frees:

```edi
_peak.broad_gauss_u 0.04()
_peak.broad_gauss_v -0.01()
_peak.broad_gauss_w 0.001()
_peak.broad_lorentz_x 0.1()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 29 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       10.52         7.59
      1      0.060      7.07         3.43   54.9% ↓
      2      0.074      6.29         2.71   20.8% ↓
      3      0.084      6.04         2.50   7.8% ↓
      4      0.092      5.89         2.38   5.0% ↓
      5      0.100      5.77         2.29   3.9% ↓
      6      0.110      5.74         2.26   1.1% ↓
      7      0.134      5.64         2.18   3.5% ↓
      8      0.143      5.30         1.92   11.8% ↓
      9      0.150      4.77         1.56   19.0% ↓
     10      0.158      4.13         1.17   24.9% ↓
     11      0.167      3.65         0.91   22.1% ↓
     12      0.174      3.59         0.88   3.1% ↓
     13      0.182      3.57         0.87   1.3% ↓
     14      0.190      3.56         0.87   0.2% ↓
     15      0.197      3.56         0.87   0.1% ↓
     16      0.204      3.56         0.87   0.1% ↓
     17      0.212      3.55         0.86   0.4% ↓
     18      0.220      3.53         0.86   1.1% ↓
     19      0.227      3.49         0.83   2.5% ↓
     20      0.237      3.42         0.80   3.7% ↓
     21      0.245      3.35         0.77   4.3% ↓
     22      0.253      3.22         0.71   7.4% ↓
     23      0.262      3.01         0.62   12.7% ↓
     24      0.271      2.83         0.55   11.3% ↓
     25      0.283      2.79         0.54   2.8% ↓
     26      0.297      2.79         0.53   0.1% ↓
     27      0.336      2.79         0.53   
  done · converged · 27 iters · reduced χ² 0.53 · Rwp 2.79 % · 0.35 s

  refined parameters (29 free):
  name            parameter                                               start        value      s.u.   change
  intensity       experiment.background[10].intensity                     467.2        446.8       2.1   4.4% ↓
  intensity       experiment.background[11].intensity                     360.3        350.9       1.8   2.6% ↓
  intensity       experiment.background[12].intensity                     353.7        341.6       1.6   3.4% ↓
  intensity       experiment.background[14.7].intensity                   298.1        290.3       1.8   2.6% ↓
  intensity       experiment.background[15.0].intensity                     272        264.6       4.2   2.7% ↓
  intensity       experiment.background[2.0].intensity                      582        581.8       6.2   
  intensity       experiment.background[2.3].intensity                      687        686.7       4.7   
  intensity       experiment.background[2.7].intensity                      949        947.5       5.6   0.2% ↓
  intensity       experiment.background[2.9].intensity                      986        992.4       8.2   0.7% ↑
  intensity       experiment.background[3.0].intensity                   1.01e3        967.9       9.0   4.2% ↓
  intensity       experiment.background[3.1].intensity                      906        888.5       5.0   1.9% ↓
  intensity       experiment.background[3.7].intensity                      609        607.7       3.7   0.2% ↓
  intensity       experiment.background[4.1].intensity                      547        551.3       4.6   0.8% ↑
  intensity       experiment.background[4.3].intensity                      690        520.0       9.7   24.6% ↓
  intensity       experiment.background[4.4].intensity                      703        511.9       9.6   27.2% ↓
  intensity       experiment.background[4.5].intensity                      486        500.8       4.6   3.0% ↑
  intensity       experiment.background[4.9].intensity                      465        455.1       4.0   2.1% ↓
  intensity       experiment.background[5.1].intensity                    445.9        432.4       2.2   3.0% ↓
  intensity       experiment.background[7].intensity                      439.1        414.6       2.1   5.6% ↓
  intensity       experiment.background[8].intensity                      448.3        442.6       2.1   1.3% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset            0.0013      -6.7e-4    1.1e-4   149.9% ↓
  scale           experiment.linked_structures[lam7o3].scale            3.24e-6    3.6035e-6 0.0094e-6   11.3% ↑
  U, deg²         experiment.peak.broad_gauss_u                            0.04        0.067     0.014 ! 67.4% ↑
  V, deg²         experiment.peak.broad_gauss_v                           -0.01      -0.0098    0.0018 ! 1.8% ↑
  W, deg²         experiment.peak.broad_gauss_w                           0.001     0.001259  0.000049 ! 25.9% ↑
  X, deg          experiment.peak.broad_lorentz_x                           0.1       0.1736    0.0039   73.6% ↑
  a, Å            structure.cell.length_a                                5.4964      5.46218   0.00019   0.6% ↓
  b, Å            structure.cell.length_b                                7.7351      7.73307   0.00028   
  c, Å            structure.cell.length_c                                5.4617      5.49044   0.00018   0.5% ↑

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      experiment.peak.broad_gauss_u: strongly correlated with V (p021) (r = -0.96)
      experiment.peak.broad_gauss_v: strongly correlated with W (p021) (r = -0.98)
      experiment.peak.broad_gauss_w: strongly correlated with V (p021) (r = -0.98)
```

## Background from the fitted model

With a fitted peak model, estimate the background again with the calculated peaks subtracted,
which follows the low-angle background better, then free the new points and fit again.

In `experiments/p021.edi`, set:

```edi
_background_estimate.mode auto
_background_estimate.n_points 20
_background_estimate.use_model subtract
```

Run `edi calc`, which places the estimated points in the file:

=== "Standalone executable"

    ```console
    edi calc pd-xray-cwl_lam7o3-p021
    ```

=== "Python package"

    ```console
    python -m edi calc pd-xray-cwl_lam7o3-p021
    ```

Then free them for the fit.

In `experiments/p021.edi`, set:

```edi
_background_estimate.mode manual
```

In `experiments/p021.edi`, add `()` after the values the stage frees:

```edi
1 2.0033379 584.028()
2 2.297792 694.012()
```

The same for every other row (18 more).

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 29 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                        4.03         1.12
      1      0.067      2.71         0.50   54.8% ↓
      2      0.080      2.71         0.50   
      3      0.115      2.71         0.50   
  done · converged · 3 iters · reduced χ² 0.50 · Rwp 2.71 % · 0.13 s

  refined parameters (29 free):
  name            parameter                                               start        value      s.u.   change
  intensity       experiment.background[10].intensity                    428.21        414.3       1.9   3.3% ↓
  intensity       experiment.background[11].intensity                    447.27        445.6       2.1   0.4% ↓
  intensity       experiment.background[12].intensity                    447.86        434.4       2.5   3.0% ↓
  intensity       experiment.background[13].intensity                     456.9        455.3       3.5   0.4% ↓
  intensity       experiment.background[14].intensity                    447.06        422.5       2.9   5.5% ↓
  intensity       experiment.background[15].intensity                    352.25        347.5       2.5   1.4% ↓
  intensity       experiment.background[16].intensity                     371.4        340.4       3.1   8.3% ↓
  intensity       experiment.background[17].intensity                    357.33        356.8       1.9   0.2% ↓
  intensity       experiment.background[18].intensity                    334.41        308.2       1.8   7.8% ↓
  intensity       experiment.background[19].intensity                    302.02        296.6       2.3   1.8% ↓
  intensity       experiment.background[1].intensity                     584.03        581.9       6.0   0.4% ↓
  intensity       experiment.background[20].intensity                    277.01        261.8       4.1   5.5% ↓
  intensity       experiment.background[2].intensity                     694.01        686.5       4.6   1.1% ↓
  intensity       experiment.background[3].intensity                      934.2        941.7       5.4   0.8% ↑
  intensity       experiment.background[4].intensity                     975.27        994.3       7.4   2.0% ↑
  intensity       experiment.background[5].intensity                     946.24        953.8       5.8   0.8% ↑
  intensity       experiment.background[6].intensity                      702.9        697.8       4.3   0.7% ↓
  intensity       experiment.background[7].intensity                        599        593.3       3.8   1.0% ↓
  intensity       experiment.background[8].intensity                     588.28        525.5       3.5   10.7% ↓
  intensity       experiment.background[9].intensity                     442.95        431.1       2.0   2.7% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset          -6.70e-4     -6.53e-4   0.98e-4   2.5% ↑
  scale           experiment.linked_structures[lam7o3].scale            3.60e-6    3.6002e-6 0.0080e-6   0.1% ↓
  U, deg²         experiment.peak.broad_gauss_u                           0.067        0.070     0.014 ! 4.2% ↑
  V, deg²         experiment.peak.broad_gauss_v                         -0.0098      -0.0100    0.0017 ! 1.8% ↓
  W, deg²         experiment.peak.broad_gauss_w                        0.001259     0.001264  0.000048 ! 0.4% ↑
  X, deg          experiment.peak.broad_lorentz_x                        0.1736       0.1714    0.0033   1.3% ↓
  a, Å            structure.cell.length_a                                5.4622      5.46218   0.00018   
  b, Å            structure.cell.length_b                                7.7331      7.73306   0.00027   
  c, Å            structure.cell.length_c                                5.4904      5.49048   0.00018   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      experiment.peak.broad_gauss_u: strongly correlated with V (p021) (r = -0.97)
      experiment.peak.broad_gauss_v: strongly correlated with W (p021) (r = -0.98)
      experiment.peak.broad_gauss_w: strongly correlated with V (p021) (r = -0.98)
```

## Atom positions

In `structures/lam7o3.edi`, add `()` after the values the stage frees:

```edi
La La 0.48() 0.25 0() c 4 1 0.5 Biso
O1 O 0.51() 0.25 0.57() c 4 1 0.5 Biso
O2 O 0.22() 0.03() 0.27() d 8 1 0.5 Biso
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 36 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                        2.71         0.51
      1      0.047      1.81         0.23   55.3% ↓
      2      0.084      1.78         0.22   3.5% ↓
      3      0.114      1.78         0.22   
      4      0.127      1.78         0.22   
      5      0.154      1.78         0.22   0.1% ↓
      6      0.183      1.78         0.22   0.4% ↓
      7      0.212      1.77         0.22   1.1% ↓
      8      0.224      1.75         0.21   2.4% ↓
      9      0.247      1.71         0.20   3.5% ↓
     10      0.287      1.69         0.20   2.8% ↓
     11      0.301      1.68         0.19   1.1% ↓
     12      0.313      1.68         0.19   0.2% ↓
     13      0.348      1.68         0.19   
     14      0.376      1.68         0.19   
  done · converged · 14 iters · reduced χ² 0.19 · Rwp 1.68 % · 0.39 s

  refined parameters (36 free):
  name            parameter                                               start        value      s.u.   change
  intensity       experiment.background[10].intensity                     414.3        408.1       1.2   1.5% ↓
  intensity       experiment.background[11].intensity                     445.6        441.6       1.3   0.9% ↓
  intensity       experiment.background[12].intensity                     434.4        431.9       1.6   0.6% ↓
  intensity       experiment.background[13].intensity                     455.3        446.5       2.2   1.9% ↓
  intensity       experiment.background[14].intensity                     422.5        421.2       1.8   0.3% ↓
  intensity       experiment.background[15].intensity                     347.5        340.0       1.6   2.2% ↓
  intensity       experiment.background[16].intensity                     340.4        340.3       1.9   
  intensity       experiment.background[17].intensity                     356.8        350.2       1.2   1.9% ↓
  intensity       experiment.background[18].intensity                     308.2        307.5       1.1   0.2% ↓
  intensity       experiment.background[19].intensity                     296.6        291.3       1.4   1.8% ↓
  intensity       experiment.background[1].intensity                      581.9        581.6       3.7   0.1% ↓
  intensity       experiment.background[20].intensity                     261.8        260.9       2.6   0.4% ↓
  intensity       experiment.background[2].intensity                      686.5        687.2       2.9   0.1% ↑
  intensity       experiment.background[3].intensity                      941.7        938.2       3.4   0.4% ↓
  intensity       experiment.background[4].intensity                      994.3        995.6       4.6   0.1% ↑
  intensity       experiment.background[5].intensity                      953.8        952.0       3.6   0.2% ↓
  intensity       experiment.background[6].intensity                      697.8        689.7       2.7   1.2% ↓
  intensity       experiment.background[7].intensity                      593.3        596.6       2.4   0.6% ↑
  intensity       experiment.background[8].intensity                      525.5        519.2       2.2   1.2% ↓
  intensity       experiment.background[9].intensity                      431.1        428.3       1.3   0.6% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset          -6.53e-4     -6.42e-4   0.64e-4   1.7% ↑
  scale           experiment.linked_structures[lam7o3].scale            3.60e-6    3.6655e-6 0.0053e-6   1.8% ↑
  U, deg²         experiment.peak.broad_gauss_u                            0.07       0.0616    0.0082 ! 12.0% ↓
  V, deg²         experiment.peak.broad_gauss_v                           -0.01      -0.0086    0.0011 ! 13.7% ↑
  W, deg²         experiment.peak.broad_gauss_w                        0.001264     0.001237  0.000030 ! 2.1% ↓
  X, deg          experiment.peak.broad_lorentz_x                        0.1714       0.1696    0.0020   1.0% ↓
  x               structure.atom_sites[La].fract_x                      0.48000     0.476638  0.000080   0.7% ↓
  z               structure.atom_sites[La].fract_z                      0.00000      0.00573   0.00022   
  x               structure.atom_sites[O1].fract_x                      0.51000       0.5086    0.0011   0.3% ↓
  z               structure.atom_sites[O1].fract_z                      0.57000       0.5667    0.0017   0.6% ↓
  x               structure.atom_sites[O2].fract_x                      0.22000       0.2207    0.0015   0.3% ↑
  y               structure.atom_sites[O2].fract_y                      0.03000      0.03316   0.00098   10.5% ↑
  z               structure.atom_sites[O2].fract_z                      0.27000       0.2768    0.0015   2.5% ↑
  a, Å            structure.cell.length_a                                5.4622      5.46222   0.00011   
  b, Å            structure.cell.length_b                                7.7331      7.73307   0.00017   
  c, Å            structure.cell.length_c                                5.4905      5.49031   0.00012   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      experiment.peak.broad_gauss_u: strongly correlated with V (p021) (r = -0.96)
      experiment.peak.broad_gauss_v: strongly correlated with W (p021) (r = -0.98)
      experiment.peak.broad_gauss_w: strongly correlated with V (p021) (r = -0.98)
```

## Displacements

La's, the mixed site's (through Ti) and O1's; O2's follows O1's.

The fit ends at reduced χ² about 0.17, well below 1. This does not mean the model fits better than the data allow: the misfit is smaller than the s.u. in the data file predict, so those s.u. are larger than the real scatter of the points. Use reduced χ² to compare the stages with each other, and judge the model by Rwp, about 1.6 %, and by the difference curve.

In `structures/lam7o3.edi`, add `()` after the values the stage frees:

```edi
La La 0.476638() 0.25 0.00573() c 4 1 0.5() Biso
Ti Ti 0 0 0 a 4 0.14286 0.5() Biso
O1 O 0.5086() 0.25 0.5667() c 4 1 0.5() Biso
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_lam7o3-p021 --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_lam7o3-p021, 1236 pts fitted / 1459 loaded, 39 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                        1.68         0.19
      1      0.049      1.62         0.18   6.5% ↓
      2      0.063      1.61         0.18   1.8% ↓
      3      0.085      1.60         0.18   0.4% ↓
      4      0.096      1.60         0.18   0.4% ↓
      5      0.126      1.60         0.18   0.2% ↓
      6      0.141      1.60         0.18   0.1% ↓
      7      0.151      1.60         0.18   0.3% ↓
      8      0.163      1.59         0.18   0.7% ↓
      9      0.190      1.58         0.17   1.1% ↓
     10      0.222      1.58         0.17   0.9% ↓
     11      0.236      1.57         0.17   0.4% ↓
     12      0.245      1.57         0.17   0.1% ↓
     13      0.275      1.57         0.17   
  done · converged · 13 iters · reduced χ² 0.17 · Rwp 1.57 % · 0.31 s

  refined parameters (39 free):
  name            parameter                                               start        value      s.u.   change
  intensity       experiment.background[10].intensity                     408.1        410.6       1.2   0.6% ↑
  intensity       experiment.background[11].intensity                     441.6        441.9       1.3   0.1% ↑
  intensity       experiment.background[12].intensity                     431.9        435.5       1.6   0.8% ↑
  intensity       experiment.background[13].intensity                     446.5        449.3       2.1   0.6% ↑
  intensity       experiment.background[14].intensity                     421.2        424.8       1.8   0.9% ↑
  intensity       experiment.background[15].intensity                       340        342.6       1.6   0.8% ↑
  intensity       experiment.background[16].intensity                     340.3        344.0       1.9   1.1% ↑
  intensity       experiment.background[17].intensity                     350.2        352.4       1.1   0.6% ↑
  intensity       experiment.background[18].intensity                     307.5        312.7       1.2   1.7% ↑
  intensity       experiment.background[19].intensity                     291.3        293.8       1.4   0.8% ↑
  intensity       experiment.background[1].intensity                      581.6        581.7       3.5   
  intensity       experiment.background[20].intensity                     260.9        261.7       2.4   0.3% ↑
  intensity       experiment.background[2].intensity                      687.2        686.9       2.7   
  intensity       experiment.background[3].intensity                      938.2        939.5       3.2   0.1% ↑
  intensity       experiment.background[4].intensity                      995.6        995.2       4.3   
  intensity       experiment.background[5].intensity                        952        952.8       3.4   0.1% ↑
  intensity       experiment.background[6].intensity                      689.7        690.0       2.6   
  intensity       experiment.background[7].intensity                      596.6        596.4       2.2   
  intensity       experiment.background[8].intensity                      519.2        520.9       2.1   0.3% ↑
  intensity       experiment.background[9].intensity                      428.3        428.3       1.2   
  2θ offset, deg  experiment.instrument.calib_twotheta_offset          -6.42e-4     -6.87e-4   0.60e-4   7.0% ↓
  scale           experiment.linked_structures[lam7o3].scale            3.67e-6    3.6802e-6 0.0061e-6   0.4% ↑
  U, deg²         experiment.peak.broad_gauss_u                          0.0616       0.0506    0.0078 ! 17.8% ↓
  V, deg²         experiment.peak.broad_gauss_v                         -0.0086     -0.00746   0.00099 ! 13.3% ↑
  W, deg²         experiment.peak.broad_gauss_w                        0.001237     0.001219  0.000028 ! 1.4% ↓
  X, deg          experiment.peak.broad_lorentz_x                        0.1696       0.1655    0.0020   2.4% ↓
  B iso, Å²       structure.atom_sites[La].adp_iso                        0.500       0.5923    0.0098   18.5% ↑
  x               structure.atom_sites[La].fract_x                      0.47664     0.476782  0.000080   
  z               structure.atom_sites[La].fract_z                      0.00573      0.00449   0.00029   21.7% ↓
  B iso, Å²       structure.atom_sites[O1].adp_iso                        0.500        0.310     0.067   38.1% ↓
  x               structure.atom_sites[O1].fract_x                      0.50860      0.50876   0.00095   
  z               structure.atom_sites[O1].fract_z                      0.56670       0.5690    0.0016   0.4% ↑
  x               structure.atom_sites[O2].fract_x                      0.22070       0.2215    0.0014   0.4% ↑
  y               structure.atom_sites[O2].fract_y                      0.03316      0.03463   0.00091   4.4% ↑
  z               structure.atom_sites[O2].fract_z                      0.27680       0.2754    0.0014   0.5% ↓
  B iso, Å²       structure.atom_sites[Ti].adp_iso                        0.500        0.402     0.014   19.6% ↓
  a, Å            structure.cell.length_a                                5.4622      5.46220   0.00011   
  b, Å            structure.cell.length_b                                7.7331      7.73301   0.00016   
  c, Å            structure.cell.length_c                                5.4903      5.49024   0.00011   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      experiment.peak.broad_gauss_u: strongly correlated with V (p021) (r = -0.97)
      experiment.peak.broad_gauss_v: strongly correlated with W (p021) (r = -0.98)
      experiment.peak.broad_gauss_w: strongly correlated with V (p021) (r = -0.98)
```

## Report

Write the HTML report of the fitted project and open it in a browser.

=== "Standalone executable"

    The standalone executable has no `report`; use the Python package.

=== "Python package"

    ```console
    python -m edi report pd-xray-cwl_lam7o3-p021 --output pd-xray-cwl_lam7o3-p021.html
    ```
