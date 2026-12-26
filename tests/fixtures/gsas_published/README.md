# GSAS-II published powder projects

The engine revision `46b3d7b541d344f9506848c37b35737b1a87ddac` contains no
GPX files. APS distributes its examples in the
[GSAS-II tutorials](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab).
The fixture inputs are verified against the Git blobs in that tutorial revision.
For `distort1.gpx`, the generator replaces the machine-local values of
`LastSavedAs`, `title`, and `Mydir` and records both the upstream and fixture
SHA-256 digests. It reads the saved model from the original GPX and verifies that
the pinned reader returns identical fields after the metadata change. The [software-examples archive at a665aa57f](https://github.com/enhantica/software-examples/blob/a665aa57f/gsas-ii/projects/README.md)
provides the versioned snapshot and the separate PbSO₄ reference. GSAS-II's
pinned reader supplies every saved numeric reference in this fixture.

| Upstream source directory | GPX files in the gate |
| --- | --- |
| [Magnetic-I/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/Magnetic-I/data) | `LaCaMnO3 base.gpx`, `LaMnO3 base.gpx` |
| [Magnetic-III/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/Magnetic-III/data) | `Ba6Co6.gpx` |
| [Magnetic-IV/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/Magnetic-IV/data) | `PrSrMnO3.gpx`, `PrSrMnO3 - Copy.gpx`, `RT PrSrMnO3.gpx` |
| [Magnetic-V/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/Magnetic-V/data) | `Mn3O4 10K.gpx` |
| [RigidBody/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/RigidBody/data) | `distort1.gpx` |
| [SimpleMagnetic/data](https://github.com/AdvancedPhotonSource/GSAS-II-tutorials/tree/494c2700cde7c92591e328fdce1515c662cf11ab/SimpleMagnetic/data) | `LaCaMnO3.gpx`, `LaCaMnO3 bbb.gpx`, `LaCaMnO3 brr.gpx`, `LaCaMnO3 rbr.gpx`, `LaCaMnO3 rrb.gpx`, `LaMnO3-try1.gpx` |
| [PbSO₄ scripting reference](https://github.com/enhantica/software-examples/blob/a665aa57f/gsas-ii/references/pbso4-cw/README.md) | `starting.gpx`, constructed in GSAS-II from its official PythonScript exercise inputs |

The PNC files in Magnetic-III and Magnetic-IV and the PNT file in Magnetic-V
contain nuclear starting models. The type-IV structures described by those
tutorials are created later. The room-temperature PrSrMnO₃ file has a powder
bank without an active phase link. The current importer names an unsupported constraint multiplier for
SimpleMagnetic's brr, rrb, and LaMnO3-try1 jobs. The rbr job has a negative Ca
Uiso and is refused for its model domain. Any opened job must match the saved
GSAS-II values.

The remaining archived GPX files exercise capabilities outside the admitted cases.

| Tutorial | GPX files and reason |
| --- | --- |
| 2DTexture | `NiTi.gpx`, `NiTi-A.gpx`, `NiTi-B.gpx`, `NiTi-C.gpx` use detector images |
| CFXraySingleCrystal and MerohedralTwins | `SSdipyridyl.gpx`, `1b.gpx`, `2b.gpx`, `3a.gpx` use single-crystal reflections |
| CIFtutorial | `NXPbSO4.gpx` uses phase-specific hydrostatic strain |
| ClusterAnalysis | `SRM.gpx` has TOF clustering inputs without a fitted phase |
| LeBail | `start.gpx` uses analytical background peaks in the Le Bail exercise |
| Magnetic-II and MDtutorials | `Cr2WO6.gpx`, `Cr2WO6 4K.gpx`, `Ba6Co6_nuc_refine.gpx` have negative isotropic displacement |
| ParameterLimits | `AllDataStart.gpx`, `SeqFit.gpx`, `SingleHistFit.gpx` use sequential limits or analytical background peaks |
| RietPlot | `PubPlotTest.gpx` uses Le Bail and a Bragg–Brentano sample shift |
| TOF-CW Joint Refinement | `NX on NAC.gpx` uses a log-interpolated background, reciprocal TOF calibration and phase-specific strain |
| TOF Sequential Single Peak Fit | `steel.gpx` uses sequential independent peak fits |

Run the fixture generator with the Python in `tools/deps/gsas-ii` from the
edi root. Pass the `gsas-ii` directory in the archived corpus and output file
as arguments. To verify the original APS bytes, also pass `--tutorial-tree`
with the recursive Git tree response for the tutorial revision. The test
consumes the frozen GPX files and their saved values without a network or
GSAS-II installation.

This product includes software produced by UChicago Argonne, LLC under
Contract No. DE-AC02-06CH11357 with the Department of Energy. The original
[GSAS-II license](LICENSE) accompanies the publisher's inputs.
