# Type IV magnetic structure fit: NiO, simulated D20 pattern

The same staged fit as the Python tutorial, on the command line. The command line fits whatever the project marks free with `()` after a value, so each stage marks its parameters in the project's files with a text editor and runs `edi fit`, which writes the fitted values back into the project for the next stage.

Fit the magnetic structure of NiO to a constant-wavelength neutron powder pattern. The pattern
is simulated: edi calculated it from the published structure on a D20-like instrument
(wavelength 1.87 Å) and counting noise was added, so the fitted values can be compared with the
ones the pattern came from. The case's PROVENANCE.md lists them.

NiO orders with k = (½, ½, ½) of its face-centred cubic cell. The magnetic cell doubles each
cubic axis, and the magnetic space group C_c2/c is a Type IV group: half of its centring
translations reverse time. The Ni moment has the form (My, My, Mz), so two components are free.

It builds the catalogue case `pd-neut-cwl_nio-d20_synthetic` step by step: the same project the
command line fits and the app's Examples open.

## Define the project

Make a folder for the project, with a folder each for its structures, experiments and analysis.

```console
mkdir -p pd-neut-cwl_nio-d20_synthetic/structures pd-neut-cwl_nio-d20_synthetic/experiments pd-neut-cwl_nio-d20_synthetic/analysis
```

Write `project.edi` in it with a text editor such as VS Code:

```edi
_edi.schema_version 3

_metadata.name pd-neut-cwl_nio-d20_synthetic
_metadata.title "NiO [C_c2/c] · D20 @ ILL, simulated"
_metadata.description "Simulated pattern · Type IV magnetic structure, k = (½, ½, ½)"
_metadata.authors .
```

## Define the structure

Download the structure from EasyDiffraction's collection into `structures`. Its CIF gives the space group, the cell and the atom sites.

=== "Standalone executable"

    ```console
    edi download-data pd-neut-cwl_nio-d20_synthetic-nio
    mv data/pd-neut-cwl_nio-d20_synthetic-nio.edi pd-neut-cwl_nio-d20_synthetic/structures/nio.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-neut-cwl_nio-d20_synthetic-nio
    mv data/pd-neut-cwl_nio-d20_synthetic-nio.edi pd-neut-cwl_nio-d20_synthetic/structures/nio.edi
    ```

## Define the experiment

Download the experiment into `experiments`: the file declares the instrument, the peak profile, the background, the structures it links and the measured data.

=== "Standalone executable"

    ```console
    edi download-data pd-neut-cwl_nio-d20_synthetic-d20
    mv data/pd-neut-cwl_nio-d20_synthetic-d20.edi pd-neut-cwl_nio-d20_synthetic/experiments/d20.edi
    ```

=== "Python package"

    ```console
    python -m edi download-data pd-neut-cwl_nio-d20_synthetic-d20
    mv data/pd-neut-cwl_nio-d20_synthetic-d20.edi pd-neut-cwl_nio-d20_synthetic/experiments/d20.edi
    ```

Then write how the project is fitted in `analysis/analysis.edi`:

```edi
_minimizer.type crysta

_fitting_mode.type single

_edi.schema_version 3
```

## Scale and peak width

The first stage frees the scale and the Gaussian width W, with the moment held. The strong
nuclear peaks, from scattering by the atoms' nuclei, set both, so they do not take up the error
of the starting moment.

In `experiments/d20.edi`, add `()` after the values the stage frees:

```edi
_peak.broad_gauss_w 0.6()
nio 0.07()
```

=== "Standalone executable"

    ```console
    edi fit pd-neut-cwl_nio-d20_synthetic --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-neut-cwl_nio-d20_synthetic --verbosity full
    ```

```text
edi fit: project pd-neut-cwl_nio-d20_synthetic, 1401 pts fitted / 1401 loaded, 2 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                       25.49        26.76
      1      0.366      7.55         2.34   91.2% ↓
      2      0.416      7.55         2.34   
  done · converged · 2 iters · reduced χ² 2.34 · Rwp 7.55 % · 0.76 s

  refined parameters (2 free):
  name            parameter                                               start        value      s.u.   change
  scale           experiment.linked_structures[nio].scale                  0.07      0.10082   0.00043   44.0% ↑
  W, deg²         experiment.peak.broad_gauss_w                             0.6       0.4092    0.0011   31.8% ↓

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
Saving project to 'pd-neut-cwl_nio-d20_synthetic'
```

## Magnetic moment

The second stage frees the two independent moment components, which the purely magnetic peaks
set, such as the first one near 2θ = 22°. The x component follows y by symmetry, so it is not
freed.

In `structures/nio.edi`, add `()` after the values the stage frees:

```edi
Ni 0.5 0.5() -1() My,My,Mz 1.22474 144.736 45
```

=== "Standalone executable"

    ```console
    edi fit pd-neut-cwl_nio-d20_synthetic --verbosity full
    ```

=== "Python package"

    ```console
    python -m edi fit pd-neut-cwl_nio-d20_synthetic --verbosity full
    ```

```text
edi fit: project pd-neut-cwl_nio-d20_synthetic, 1401 pts fitted / 1401 loaded, 4 free
   iter   time (s)   Rwp (%)  reduced χ²   change
                        7.55         2.35
      1      1.148      5.04         1.05   55.3% ↓
  done · converged · 1 iters · reduced χ² 1.05 · Rwp 5.04 % · 1.50 s

  refined parameters (4 free):
  name            parameter                                               start        value      s.u.   change
  scale           experiment.linked_structures[nio].scale               0.10082      0.09984   0.00029   1.0% ↓
  W, deg²         experiment.peak.broad_gauss_w                          0.4092      0.40931   0.00069   
  My, μB          structure.atom_site_moment[Ni].crystalaxis_y           0.5000         0.73      0.11 ! 45.9% ↑
  Mz, μB          structure.atom_site_moment[Ni].crystalaxis_z          -1.0000       -1.599     0.063 ! 59.9% ↓

  - start   the value before the fit
  - value   the fitted value, where the least-squares fit ends: the weighted sum of squared residuals is smallest
  - s.u.    its standard uncertainty, the square root of its diagonal element of the fit's covariance matrix
  - change  how far the fit moved it, in % of the start: ↑ up, ↓ down
  - !       a poorly determined or strongly correlated parameter:
      structure.atom_site_moment[Ni].crystalaxis_y: strongly correlated with Ni Mz (nio) (r = 0.96)
      structure.atom_site_moment[Ni].crystalaxis_z: strongly correlated with Ni My (nio) (r = 0.96)
Saving project to 'pd-neut-cwl_nio-d20_synthetic'
```

## Report

Write the HTML report of the fitted project and open it in a browser.

=== "Standalone executable"

    The standalone executable has no `report`; use the Python package.

=== "Python package"

    ```console
    python -m edi report pd-neut-cwl_nio-d20_synthetic --output pd-neut-cwl_nio-d20_synthetic.html
    ```
