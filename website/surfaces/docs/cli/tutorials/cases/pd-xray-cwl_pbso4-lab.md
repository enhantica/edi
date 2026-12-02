# Rietveld fit: PbSO₄, laboratory X-ray

The same staged fit as the Python tutorial, on the command line. The command line fits whatever the project marks free with `()` after a value, so each stage marks its parameters in the project's files with a text editor and runs `edi fit`, which writes the fitted values back into the project for the next stage.

Fit PbSO₄ to the Rietveld round robin's laboratory X-ray pattern, with the Cu K&alpha; doublet
and Bérar-Baldinozzi asymmetry.

It builds the catalogue case `pd-xray-cwl_pbso4-lab` step by step: the same project the command
line fits and the app's Examples open.

## Define the project

Make a folder for the project, with a folder each for its structures, experiments and analysis.

```console
mkdir -p pd-xray-cwl_pbso4-lab/structures pd-xray-cwl_pbso4-lab/experiments pd-xray-cwl_pbso4-lab/analysis
```

Write `project.edi` in it with a text editor such as VS Code:

```edi
_edi.schema_version 3

_metadata.name pd-xray-cwl_pbso4-lab
_metadata.title "PbSO₄ [Pnma] · Laboratory X-ray"
_metadata.description "Rietveld round-robin data · Cu Kα doublet · Bérar-Baldinozzi asymmetry"
_metadata.authors .
```

## Define the structure

Download the structure from EasyDiffraction's collection into `structures`. Its CIF gives the space group, the cell and the atom sites.

=== "Standalone executable"

    ```console
    edi download-data pd-xray-cwl_pbso4-lab-pbso4
    mv data/pd-xray-cwl_pbso4-lab-pbso4.edi pd-xray-cwl_pbso4-lab/structures/pbso4.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-xray-cwl_pbso4-lab-pbso4
    mv data/pd-xray-cwl_pbso4-lab-pbso4.edi pd-xray-cwl_pbso4-lab/structures/pbso4.edi
    ```

## Define the experiment

Download the experiment into `experiments`: the file declares the instrument, the peak profile, the background, the structures it links and the measured data.

=== "Standalone executable"

    ```console
    edi download-data pd-xray-cwl_pbso4-lab-lab
    mv data/pd-xray-cwl_pbso4-lab-lab.edi pd-xray-cwl_pbso4-lab/experiments/lab.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-xray-cwl_pbso4-lab-lab
    mv data/pd-xray-cwl_pbso4-lab-lab.edi pd-xray-cwl_pbso4-lab/experiments/lab.edi
    ```

Then write how the project is fitted in `analysis/analysis.edi`:

```edi
_minimizer.type crysta

_fitting_mode.type single

_edi.schema_version 3
```

## Scale and 2θ zero

The 2θ zero first: freed together with the cell from the start, the two pull against each
other and the fit cannot take a step.

In `experiments/lab.edi`, add `()` after the values the stage frees:

```edi
_instrument.calib_twotheta_offset 0()
pbso4 0.001()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 2 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                      114.69       551.55
      1      0.130     53.17       118.53   78.5% ↓
      2      0.146     51.27       110.20   7.0% ↓
      3      0.158     49.26       101.75   7.7% ↓
      4      0.171     47.28        93.72   7.9% ↓
      5      0.182     45.50        86.81   7.4% ↓
      6      0.194     44.08        81.48   6.1% ↓
      7      0.208     43.08        77.81   4.5% ↓
      8      0.221     42.43        75.49   3.0% ↓
      9      0.237     42.04        74.09   1.9% ↓
     10      0.252     41.80        73.27   1.1% ↓
     11      0.265     41.67        72.80   0.6% ↓
     12      0.280     41.59        72.54   0.4% ↓
     13      0.297     41.55        72.39   0.2% ↓
     14      0.312     41.53        72.31   0.1% ↓
     15      0.335     41.52        72.27   0.1% ↓
     16      0.358     41.51        72.25   
     17      0.374     41.51        72.23   
     18      0.421     41.50        72.23   
  done · converged · 18 iters · reduced χ² 72.23 · Rwp 41.50 % · 0.47 s

  refined parameters (2 free):
  name            parameter                                               start        value      s.u.   change
  2θ offset, deg  experiment.instrument.calib_twotheta_offset            0.0000     -0.10542   0.00046   
  scale           experiment.linked_structures[pbso4].scale               0.001     5.550e-4  0.051e-4   44.5% ↓

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Cell

In `structures/pbso4.edi`, add `()` after the values the stage frees:

```edi
_cell.length_a 8.47()
_cell.length_b 5.39()
_cell.length_c 6.95()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 5 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       41.50        72.26
      1      0.147     32.67        44.77   38.0% ↓
      2      0.163     31.46        41.51   7.3% ↓
      3      0.177     30.71        39.56   4.7% ↓
      4      0.247     30.67        39.45   0.3% ↓
      5      0.263     30.50        39.01   1.1% ↓
      6      0.279     30.46        38.93   0.2% ↓
      7      0.305     30.41        38.80   0.3% ↓
      8      0.323     30.37        38.68   0.3% ↓
      9      0.339     30.33        38.58   0.3% ↓
     10      0.353     30.28        38.47   0.3% ↓
     11      0.368     30.25        38.38   0.3% ↓
     12      0.385     30.22        38.31   0.2% ↓
     13      0.399     30.20        38.26   0.1% ↓
     14      0.413     30.17        38.20   0.2% ↓
     15      0.428     30.14        38.12   0.2% ↓
     16      0.445     30.11        38.04   0.2% ↓
     17      0.458     30.09        37.99   0.1% ↓
     18      0.474     30.09        37.97   0.1% ↓
     19      0.489     30.08        37.96   
     20      0.509     30.08        37.96   
     21      0.533     30.08        37.96   
     22      0.560     30.08        37.95   
     23      0.581     30.08        37.95   
     24      0.612     30.08        37.95   
  done · converged · 24 iters · reduced χ² 37.95 · Rwp 30.08 % · 0.65 s

  refined parameters (5 free):
  name            parameter                                               start        value      s.u.   change
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.1054     -0.04476   0.00042   57.5% ↑
  scale           experiment.linked_structures[pbso4].scale             5.55e-4     6.419e-4  0.041e-4   15.7% ↑
  a, Å            structure.cell.length_a                                8.4700     8.479624  0.000051 ! 0.1% ↑
  b, Å            structure.cell.length_b                                5.3900     5.398584  0.000078   0.2% ↑
  c, Å            structure.cell.length_c                                6.9500     6.959131  0.000090 ! 0.1% ↑

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      structure.cell.length_a: strongly correlated with c (pbso4) (r = -1.00)
      structure.cell.length_c: strongly correlated with a (pbso4) (r = -1.00)
```

## Background

The six Chebyshev terms.

In `experiments/lab.edi`, add `()` after the values the stage frees:

```edi
1 0 140()
2 1 0()
```

The same for every other row (4 more).

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 11 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       30.08        37.99
      1      0.246     29.26        35.97   5.3% ↓
  done · converged · 1 iters · reduced χ² 35.97 · Rwp 29.26 % · 0.27 s

  refined parameters (11 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                             140          150       110 ! 5.9% ↑
  coefficient     experiment.background[2].coef                               0           23        24 ! 
  coefficient     experiment.background[3].coef                               0            2        60 ! 
  coefficient     experiment.background[4].coef                               0         23.2       6.4 ! 
  coefficient     experiment.background[5].coef                               0        -15.3       6.5 ! 
  coefficient     experiment.background[6].coef                               0         -2.7       2.6   
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0448     -0.04474   0.00064   
  scale           experiment.linked_structures[pbso4].scale             6.42e-4     6.333e-4  0.042e-4   1.3% ↓
  a, Å            structure.cell.length_a                                8.4796      8.47962   0.00013   
  b, Å            structure.cell.length_b                                5.3986     5.398582  0.000081   
  c, Å            structure.cell.length_c                                6.9591      6.95914   0.00011   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      experiment.background[1].coef: strongly correlated with 3 coefficient (lab) (r = -1.00)
      experiment.background[2].coef: strongly correlated with 3 coefficient (lab) (r = 1.00)
      experiment.background[3].coef: strongly correlated with 1 coefficient (lab) (r = -1.00)
      experiment.background[4].coef: strongly correlated with 2 coefficient (lab) (r = 0.95)
      experiment.background[5].coef: strongly correlated with 1 coefficient (lab) (r = 0.95)
```

## Peak widths

In `experiments/lab.edi`, add `()` after the values the stage frees:

```edi
_peak.broad_gauss_u 0.02()
_peak.broad_gauss_v -0.02()
_peak.broad_gauss_w 0.008()
_peak.mixing_eta_0 0.5()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 15 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       29.28        36.02
      1      0.224     13.46         7.62   78.8% ↓
      2      0.271     13.46         7.62   
      3      0.313     13.46         7.62   
  done · converged · 3 iters · reduced χ² 7.62 · Rwp 13.46 % · 0.34 s

  refined parameters (15 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                             150       111.63      0.99   25.6% ↓
  coefficient     experiment.background[2].coef                              23         30.4       1.5   32.3% ↑
  coefficient     experiment.background[3].coef                               2         13.2       1.2   560.9% ↑
  coefficient     experiment.background[4].coef                            23.2         10.1       1.1   56.3% ↓
  coefficient     experiment.background[5].coef                           -15.3        -7.18      0.92   53.1% ↑
  coefficient     experiment.background[6].coef                            -2.7        -6.72      0.90   149.0% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0447     -0.04574   0.00048   2.2% ↓
  scale           experiment.linked_structures[pbso4].scale             6.33e-4     8.503e-4  0.026e-4   34.3% ↑
  U, deg²         experiment.peak.broad_gauss_u                            0.02       0.0484    0.0020   142.1% ↑
  V, deg²         experiment.peak.broad_gauss_v                           -0.02      -0.0216    0.0020   7.9% ↓
  W, deg²         experiment.peak.broad_gauss_w                           0.008      0.01047   0.00046   30.8% ↑
  Eta0            experiment.peak.mixing_eta_0                              0.5        0.827     0.011   65.5% ↑
  a, Å            structure.cell.length_a                                8.4796      8.47967   0.00013   
  b, Å            structure.cell.length_b                                5.3986     5.398177  0.000084   
  c, Å            structure.cell.length_c                                6.9591      6.95956   0.00011   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Peak asymmetry

In `experiments/lab.edi`, add `()` after the values the stage frees:

```edi
_peak.asym_beba_a0 0()
_peak.asym_beba_b0 0()
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 17 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       13.46         7.62
      1      0.210     12.76         6.84   10.2% ↓
  done · converged · 1 iters · reduced χ² 6.84 · Rwp 12.76 % · 0.24 s

  refined parameters (17 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                          111.63       112.20      0.77   0.5% ↑
  coefficient     experiment.background[2].coef                            30.4         31.7       1.1   4.3% ↑
  coefficient     experiment.background[3].coef                            13.2         13.9       1.0   5.4% ↑
  coefficient     experiment.background[4].coef                            10.1        11.18      0.97   10.7% ↑
  coefficient     experiment.background[5].coef                           -7.18        -6.92      0.87   3.6% ↑
  coefficient     experiment.background[6].coef                           -6.72        -6.80      0.85   1.2% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0457      -0.0328    0.0012   28.3% ↑
  scale           experiment.linked_structures[pbso4].scale             8.50e-4     8.532e-4  0.025e-4   0.3% ↑
  A₀              experiment.peak.asym_beba_a0                                0      -0.2130    0.0087   
  B₀              experiment.peak.asym_beba_b0                                0      -0.0344    0.0014   
  U, deg²         experiment.peak.broad_gauss_u                          0.0484       0.0553    0.0020   14.3% ↑
  V, deg²         experiment.peak.broad_gauss_v                         -0.0216      -0.0305    0.0019   41.3% ↓
  W, deg²         experiment.peak.broad_gauss_w                         0.01047      0.01275   0.00046   21.8% ↑
  Eta0            experiment.peak.mixing_eta_0                            0.827        0.820     0.010   0.8% ↓
  a, Å            structure.cell.length_a                                8.4797      8.48069   0.00014   
  b, Å            structure.cell.length_b                                5.3982     5.398838  0.000090   
  c, Å            structure.cell.length_c                                6.9596      6.96039   0.00012   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Lead and sulphur positions

X-rays see the heavy atoms first, so their coordinates come before the oxygens'.

In `structures/pbso4.edi`, add `()` after the values the stage frees:

```edi
Pb Pb 0.19() 0.25 0.17() c 4 1 0.5 Biso
S S 0.07() 0.25 0.68() c 4 1 0.5 Biso
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 21 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       12.76         6.85
      1      0.292     11.93         5.99   12.5% ↓
  done · converged · 1 iters · reduced χ² 5.99 · Rwp 11.93 % · 0.34 s

  refined parameters (21 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                           112.2       113.26      0.72   0.9% ↑
  coefficient     experiment.background[2].coef                            31.7         35.9       1.1   13.2% ↑
  coefficient     experiment.background[3].coef                            13.9        16.99      0.95   22.2% ↑
  coefficient     experiment.background[4].coef                           11.18        14.62      0.92   30.7% ↑
  coefficient     experiment.background[5].coef                           -6.92        -5.41      0.82   21.8% ↑
  coefficient     experiment.background[6].coef                            -6.8        -5.27      0.80   22.5% ↑
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0328      -0.0325    0.0011   1.1% ↑
  scale           experiment.linked_structures[pbso4].scale             8.53e-4     8.576e-4  0.023e-4   0.5% ↑
  A₀              experiment.peak.asym_beba_a0                           -0.213      -0.2054    0.0081   3.6% ↑
  B₀              experiment.peak.asym_beba_b0                          -0.0344      -0.0328    0.0013   4.6% ↑
  U, deg²         experiment.peak.broad_gauss_u                          0.0553       0.0565    0.0019   2.2% ↑
  V, deg²         experiment.peak.broad_gauss_v                         -0.0305      -0.0317    0.0018   4.0% ↓
  W, deg²         experiment.peak.broad_gauss_w                         0.01275      0.01292   0.00044   1.3% ↑
  Eta0            experiment.peak.mixing_eta_0                             0.82       0.8285    0.0093   1.0% ↑
  x               structure.atom_sites[Pb].fract_x                      0.19000     0.187751  0.000098   1.2% ↓
  z               structure.atom_sites[Pb].fract_z                      0.17000      0.16779   0.00013   1.3% ↓
  x               structure.atom_sites[S].fract_x                       0.07000      0.06528   0.00056   6.7% ↓
  z               structure.atom_sites[S].fract_z                       0.68000      0.68668   0.00075   1.0% ↑
  a, Å            structure.cell.length_a                                8.4807      8.48070   0.00013   
  b, Å            structure.cell.length_b                                5.3988     5.398876  0.000084   
  c, Å            structure.cell.length_c                                6.9604      6.96043   0.00011   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Oxygen positions

In `structures/pbso4.edi`, add `()` after the values the stage frees:

```edi
O1 O 0.91() 0.25 0.6() c 4 1 0.5 Biso
O2 O 0.19() 0.25 0.54() c 4 1 0.5 Biso
O3 O 0.08() 0.03() 0.81() d 8 1 0.5 Biso
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 28 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       11.93         6.00
      1      0.368     11.83         5.90   1.7% ↓
  done · converged · 1 iters · reduced χ² 5.90 · Rwp 11.83 % · 0.40 s

  refined parameters (28 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                          113.26       112.46      0.73   0.7% ↓
  coefficient     experiment.background[2].coef                            35.9         35.5       1.1   1.2% ↓
  coefficient     experiment.background[3].coef                           16.99        16.98      0.95   
  coefficient     experiment.background[4].coef                           14.62        14.04      0.92   3.9% ↓
  coefficient     experiment.background[5].coef                           -5.41        -5.43      0.82   0.4% ↓
  coefficient     experiment.background[6].coef                           -5.27        -5.37      0.80   1.9% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0325      -0.0327    0.0011   0.5% ↓
  scale           experiment.linked_structures[pbso4].scale             8.58e-4     8.600e-4  0.023e-4   0.3% ↑
  A₀              experiment.peak.asym_beba_a0                          -0.2054      -0.2021    0.0081   1.6% ↑
  B₀              experiment.peak.asym_beba_b0                          -0.0328      -0.0323    0.0013   1.4% ↑
  U, deg²         experiment.peak.broad_gauss_u                          0.0565       0.0560    0.0019   0.8% ↓
  V, deg²         experiment.peak.broad_gauss_v                         -0.0317      -0.0313    0.0018   1.2% ↑
  W, deg²         experiment.peak.broad_gauss_w                         0.01292      0.01288   0.00043   0.3% ↓
  Eta0            experiment.peak.mixing_eta_0                           0.8285       0.8283    0.0093   
  x               structure.atom_sites[O1].fract_x                      0.91000       0.9062    0.0014   0.4% ↓
  z               structure.atom_sites[O1].fract_z                      0.60000       0.5928    0.0016   1.2% ↓
  x               structure.atom_sites[O2].fract_x                      0.19000       0.1822    0.0016   4.1% ↓
  z               structure.atom_sites[O2].fract_z                      0.54000       0.5530    0.0018   2.4% ↑
  x               structure.atom_sites[O3].fract_x                      0.08000      0.07793   0.00092   2.6% ↓
  y               structure.atom_sites[O3].fract_y                      0.03000       0.0240    0.0014   20.0% ↓
  z               structure.atom_sites[O3].fract_z                      0.81000       0.8141    0.0014   0.5% ↑
  x               structure.atom_sites[Pb].fract_x                      0.18775     0.187854  0.000099   0.1% ↑
  z               structure.atom_sites[Pb].fract_z                      0.16779      0.16792   0.00013   0.1% ↑
  x               structure.atom_sites[S].fract_x                       0.06528      0.06391   0.00059   2.1% ↓
  z               structure.atom_sites[S].fract_z                       0.68668      0.68659   0.00076   
  a, Å            structure.cell.length_a                                8.4807      8.48066   0.00013   
  b, Å            structure.cell.length_b                                5.3989     5.398869  0.000083   
  c, Å            structure.cell.length_c                                6.9604      6.96039   0.00011   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Displacements

The correlations after this stage show how far the oxygen displacements can be told apart; the
case keeps them separate.

In `structures/pbso4.edi`, add `()` after the values the stage frees:

```edi
Pb Pb 0.187854() 0.25 0.16792() c 4 1 0.5() Biso
S S 0.06391() 0.25 0.68659() c 4 1 0.5() Biso
O1 O 0.9062() 0.25 0.5928() c 4 1 0.5() Biso
O2 O 0.1822() 0.25 0.5530() c 4 1 0.5() Biso
O3 O 0.07793() 0.0240() 0.8141() d 8 1 0.5() Biso
```

=== "Standalone executable"

    ```console
    edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-xray-cwl_pbso4-lab --verbosity full
    ```

```text
edi fit: project pd-xray-cwl_pbso4-lab, 5799 pts fitted / 6001 loaded, 33 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       11.83         5.90
      1      0.250      8.40         2.98   49.6% ↓
      2      0.285      8.40         2.98   
  done · converged · 2 iters · reduced χ² 2.98 · Rwp 8.40 % · 0.32 s

  refined parameters (33 free):
  name            parameter                                               start        value      s.u.   change
  coefficient     experiment.background[1].coef                          112.46       148.82      0.63   32.3% ↑
  coefficient     experiment.background[2].coef                            35.5        78.71      0.86   121.7% ↑
  coefficient     experiment.background[3].coef                           16.98        12.06      0.67   29.0% ↓
  coefficient     experiment.background[4].coef                           14.04         4.48      0.66   68.1% ↓
  coefficient     experiment.background[5].coef                           -5.43        -6.13      0.58   13.0% ↓
  coefficient     experiment.background[6].coef                           -5.37       -12.30      0.58   129.0% ↓
  2θ offset, deg  experiment.instrument.calib_twotheta_offset           -0.0327     -0.03246   0.00084   0.7% ↑
  scale           experiment.linked_structures[pbso4].scale             8.60e-4     9.810e-4  0.025e-4   14.1% ↑
  A₀              experiment.peak.asym_beba_a0                          -0.2021      -0.2063    0.0059   2.1% ↓
  B₀              experiment.peak.asym_beba_b0                          -0.0323     -0.03230   0.00088   
  U, deg²         experiment.peak.broad_gauss_u                           0.056      0.02036   0.00088   63.6% ↓
  V, deg²         experiment.peak.broad_gauss_v                         -0.0313      -0.0100    0.0011   68.1% ↑
  W, deg²         experiment.peak.broad_gauss_w                         0.01288      0.01222   0.00029   5.1% ↓
  Eta0            experiment.peak.mixing_eta_0                           0.8283       0.7103    0.0061   14.2% ↓
  B iso, Å²       structure.atom_sites[O1].adp_iso                        0.500         1.04      0.21   107.0% ↑
  x               structure.atom_sites[O1].fract_x                      0.90620      0.90756   0.00098   0.1% ↑
  z               structure.atom_sites[O1].fract_z                      0.59280       0.5948    0.0012   0.3% ↑
  B iso, Å²       structure.atom_sites[O2].adp_iso                        0.500         1.42      0.21   184.1% ↑
  x               structure.atom_sites[O2].fract_x                      0.18220       0.1866    0.0012   2.4% ↑
  z               structure.atom_sites[O2].fract_z                      0.55300       0.5382    0.0015   2.7% ↓
  B iso, Å²       structure.atom_sites[O3].adp_iso                        0.500         1.28      0.14   156.1% ↑
  x               structure.atom_sites[O3].fract_x                      0.07793      0.07822   0.00067   0.4% ↑
  y               structure.atom_sites[O3].fract_y                      0.02400      0.02559   0.00094   6.6% ↑
  z               structure.atom_sites[O3].fract_z                      0.81410      0.81447   0.00099   
  B iso, Å²       structure.atom_sites[Pb].adp_iso                        0.500        1.605     0.017   221.1% ↑
  x               structure.atom_sites[Pb].fract_x                      0.18785     0.187933  0.000076   
  z               structure.atom_sites[Pb].fract_z                      0.16792      0.16739   0.00012   0.3% ↓
  B iso, Å²       structure.atom_sites[S].adp_iso                         0.500        1.026     0.078   105.2% ↑
  x               structure.atom_sites[S].fract_x                       0.06391      0.06369   0.00044   0.3% ↓
  z               structure.atom_sites[S].fract_z                       0.68659      0.68360   0.00059   0.4% ↓
  a, Å            structure.cell.length_a                                8.4807     8.480763  0.000089   
  b, Å            structure.cell.length_b                                5.3989     5.398867  0.000059   
  c, Å            structure.cell.length_c                                6.9604     6.960385  0.000076   

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
```

## Report

Write the HTML report of the fitted project and open it in a browser.

=== "Standalone executable"

    The standalone executable has no `report`; use the Python package.

=== "Python package"

    ```console
    python -m edi report pd-xray-cwl_pbso4-lab --output pd-xray-cwl_pbso4-lab.html
    ```
