# %% [markdown]
# # PbSO4 and LiF — powder X-ray CW — laboratory source
#
# Two laboratory patterns with the Cu K-alpha doublet, a monochromator and the X-ray form factors
# and anomalous dispersion. Anglesite, from the X-ray Rietveld round robin (R. J. Hill, J. Appl.
# Cryst. 25, 589 (1992)), adds peak asymmetry, and lithium fluoride adds cylinder absorption.
#
# **The references** are FullProf calculations with every parameter fixed.
#
# **Polarization.** For characteristic radiation FullProf multiplies the Lorentz factor by
# `1 + Cthm cos²(2θ)`. That is twice `P = 1 - K + K cos²(2θ_m) cos²(2θ)` at `K = 0.5` and
# `2θ_m = acos(√Cthm)`, so both patterns use `K = 0.5` and twice FullProf's scale.

# %%
from edi import ExperimentFactory
from edi import Parameter
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Asymmetry, anglesite
#
# FullProf combines the Thompson-Cox-Hastings pseudo-Voigt with Bérar-Baldinozzi asymmetry.
# EasyDiffraction pairs this asymmetry with the plain pseudo-Voigt, which has one width. So the
# widths, the mixing and the four asymmetry coefficients are fitted to FullProf's calculated
# pattern, and everything else is FullProf's value.

# %% [markdown]
# ### Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-xray-cwl_pbso4-lab_round-robin'
FULLPROF_PRF_FILE = 'pbsox.prf'
FULLPROF_SUM_FILE = 'pbsox.sum'
FULLPROF_BAC_FILE = 'pbsox.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'P n m a'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 8.485900  # FullProf a
FULLPROF_CELL_LENGTH_B = 5.402259  # FullProf b
FULLPROF_CELL_LENGTH_C = 6.964587  # FullProf c
FULLPROF_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical), Biso
    ('Pb', 'Pb', 'c', (0.18822, 0.25, 0.16711), 1.0, 1.86290),
    ('S', 'S', 'c', (0.06306, 0.25, 0.68485), 1.0, 1.34971),
    ('O1', 'O', 'c', (0.90281, 0.25, 0.59724), 1.0, 1.19713),
    ('O2', 'O', 'c', (0.18443, 0.25, 0.54586), 1.0, 2.56174),
    ('O3', 'O', 'd', (0.08094, 0.02239, 0.81289), 1.0, 1.37463),
]

# Experiment
FULLPROF_ZERO = 0.00363  # FullProf Zero
FULLPROF_SCALE = 0.0004703142  # FullProf Scale
FULLPROF_WAVELENGTH = 1.540560  # FullProf Lambda1
FULLPROF_WAVELENGTH_2 = 1.544400  # FullProf Lambda2
FULLPROF_WAVELENGTH_2_TO_1_RATIO = 0.5  # FullProf Ratio
FULLPROF_CTHM = 0.8  # FullProf Cthm = cos^2(2theta_m)
POLARIZATION_COEFFICIENT = 0.5  # characteristic radiation (FullProf Ilo = 0)
MONOCHROMATOR_TWOTHETA = 26.5650511771  # acos(sqrt(Cthm)) in degrees
U_START = 0.065374  # FullProf's TCH FWHM, fitted as Caglioti U, V, W
V_START = -0.102354
W_START = 0.047897
ETA_0_START = 0.625  # FullProf's TCH mixing, fitted as eta_0 + eta_1 2theta
FULLPROF_WDT = 48.0  # FullProf Wdt
FULLPROF_ASY_1 = -0.41356  # FullProf Asy1 (P1)
FULLPROF_ASY_2 = 0.0  # FullProf Asy2 (P2)
FULLPROF_ASY_3 = 1.26777  # FullProf Asy3 (P3)
FULLPROF_ASY_4 = 0.0  # FullProf Asy4 (P4)
FULLPROF_ASY_LIM = 160.0  # FullProf AsyLim
FULLPROF_EXCLUDED_REGIONS = [(0.0, 10.0), (154.0, 180.0)]  # FullProf excluded regions

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    FULLPROF_BAC_FILE,
    FULLPROF_ZERO,
)

# %% [markdown]
# ### Define the structure

# %%
structure = StructureFactory.from_dict({
    'name': 'pbso4',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
    'cell': {
        'length_a': FULLPROF_CELL_LENGTH_A,
        'length_b': FULLPROF_CELL_LENGTH_B,
        'length_c': FULLPROF_CELL_LENGTH_C,
    },
    'atom_sites': [
        {
            'id': site_id,
            'type_symbol': type_symbol,
            'wyckoff_letter': wyckoff,
            'fract': fract,
            'occupancy': occupancy,
            'adp_iso': adp_iso,
        }
        for site_id, type_symbol, wyckoff, fract, occupancy, adp_iso in FULLPROF_ATOM_SITES
    ],
})

# %% [markdown]
# ### Define the experiment
#
# The X-ray experiment as project-file text: the doublet, the polarization at twice FullProf's
# scale, and the pseudo-Voigt with Bérar-Baldinozzi asymmetry at its starting values.

# %%
excluded_rows = '\n'.join(
    f'{index} {start} {end}'
    for index, (start, end) in enumerate(FULLPROF_EXCLUDED_REGIONS, start=1)
)
experiment = ExperimentFactory.from_cif_str(f"""data_pbso4
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_scattering_source.xray_form_factor it1992
_scattering_source.xray_dispersion sasaki1989
_peak_profile.function cwl_pseudo_voigt_berar_baldinozzi
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument_profile.broad_gauss_u {U_START}
_instrument_profile.broad_gauss_v {V_START}
_instrument_profile.broad_gauss_w {W_START}
_peak_profile.mixing_eta_0 {ETA_0_START}
_peak_profile.mixing_eta_1 0
_instrument_profile.asym_bb_a0 {-FULLPROF_ASY_1 - 3.0 * FULLPROF_ASY_2}
_instrument_profile.asym_bb_b0 {-FULLPROF_ASY_2}
_instrument_profile.asym_bb_a1 {-FULLPROF_ASY_3 - 3.0 * FULLPROF_ASY_4}
_instrument_profile.asym_bb_b1 {-FULLPROF_ASY_4}
_instrument_profile.asym_bb_limit {FULLPROF_ASY_LIM}
_instrument.calib_twotheta_offset {FULLPROF_ZERO}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.setup_wavelength_2 {FULLPROF_WAVELENGTH_2}
_instrument.setup_wavelength_2_to_1_ratio {FULLPROF_WAVELENGTH_2_TO_1_RATIO}
_instrument.setup_polarization_coefficient {POLARIZATION_COEFFICIENT}
_instrument.setup_monochromator_twotheta {MONOCHROMATOR_TWOTHETA}
loop_
_excluded_region.id
_excluded_region.start
_excluded_region.end
{excluded_rows}
loop_
_linked_structure.structure_id
_linked_structure.scale
pbso4 {2.0 * FULLPROF_SCALE}
""")

# %% [markdown]
# ### Build the project

# %%
project_pbso4 = Project()
project_pbso4.structure = structure
project_pbso4.experiment = experiment
# The pseudo-Voigt is fitted to FullProf's calculated pattern, so it is the target here.
verify.set_reference_as_measured(project_pbso4.experiment, x, calc_fullprof)

# %% [markdown]
# ### Fit the pseudo-Voigt and its asymmetry to FullProf
#
# The widths, the mixing and the four coefficients are free; the structure, the scale and the
# instrument stay at FullProf's values.

# %%
experiment = project_pbso4.experiment
parameters = (
    experiment.instrument_profile.broad_gauss_u,
    experiment.instrument_profile.broad_gauss_v,
    experiment.instrument_profile.broad_gauss_w,
    experiment.peak_profile.mixing_eta_0,
    experiment.peak_profile.mixing_eta_1,
    experiment.instrument_profile.asym_bb_a0,
    experiment.instrument_profile.asym_bb_b0,
    experiment.instrument_profile.asym_bb_a1,
    experiment.instrument_profile.asym_bb_b1,
)
for parameter in parameters:
    parameter.free = True

project_pbso4.analysis.fit()
project_pbso4.analysis.calculate()

# %% [markdown]
# ### EasyDiffraction and FullProf

# %%
reference = verify.restrict_to_included(project_pbso4.experiment, calc_fullprof)
calc_edi = verify.restrict_to_included(
    project_pbso4.experiment, project_pbso4.experiment.data.intensity_calc
)
verify.show_pattern_comparison(
    project_pbso4,
    project_pbso4.experiment,
    reference=reference,
    candidate=calc_edi,
    reference_label=FULLPROF_LABEL,
)

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=1.2,
        max_deviation_percent=1.0,
        min_intensity_ratio=0.995,
        max_intensity_ratio=1.001,
        min_correlation=0.99993,
    ),
)

# %% [markdown]
# ## Absorption, lithium fluoride
#
# The Thompson-Cox-Hastings pseudo-Voigt with the doublet, the polarization and the absorption of
# a cylindrical sample, μR = 0.9. Every value is FullProf's and nothing is fitted.

# %% [markdown]
# ### Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-xray-cwl_lif_doublet-absorption-polarization'
FULLPROF_PRF_FILE = 'lif_doublet_absorption_polarized.prf'
FULLPROF_SUM_FILE = 'lif_doublet_absorption_polarized.sum'
FULLPROF_BAC_FILE = 'lif_doublet_absorption_polarized.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'F m -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 4.0267  # FullProf a
FULLPROF_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical), Biso
    ('Li1', 'Li', 'a', (0.0, 0.0, 0.0), 1.0, 1.2),
    ('F1', 'F', 'b', (0.5, 0.5, 0.5), 1.0, 0.8),
]
# Experiment
FULLPROF_ZERO = 0.0  # FullProf Zero
FULLPROF_SCALE = 0.01  # FullProf Scale
FULLPROF_WAVELENGTH = 1.540560  # FullProf Lambda1
FULLPROF_WAVELENGTH_2 = 1.544400  # FullProf Lambda2
FULLPROF_WAVELENGTH_2_TO_1_RATIO = 0.5  # FullProf Ratio
FULLPROF_U = 0.048457  # FullProf U
FULLPROF_V = -0.083053  # FullProf V
FULLPROF_W = 0.040000  # FullProf W
FULLPROF_X = 0.0  # FullProf X
FULLPROF_Y = 0.049268  # FullProf Y
FULLPROF_WDT = 48.0  # FullProf Wdt
FULLPROF_MU_R = 0.9  # FullProf muR

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    FULLPROF_BAC_FILE,
    FULLPROF_ZERO,
)

# %% [markdown]
# ### Define the structure

# %%
structure = StructureFactory.from_dict({
    'name': 'lif',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
    'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
    'atom_sites': [
        {
            'id': site_id,
            'type_symbol': type_symbol,
            'wyckoff_letter': wyckoff,
            'fract': fract,
            'occupancy': occupancy,
            'adp_iso': adp_iso,
        }
        for site_id, type_symbol, wyckoff, fract, occupancy, adp_iso in FULLPROF_ATOM_SITES
    ],
})

# %% [markdown]
# ### Define the experiment

# %%
experiment = ExperimentFactory.from_cif_str(f"""data_lif
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_scattering_source.xray_form_factor it1992
_scattering_source.xray_dispersion sasaki1989
_peak_profile.function cwl_tch_pseudo_voigt
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_instrument_profile.broad_lorentz_x {FULLPROF_X}
_instrument_profile.broad_lorentz_y {FULLPROF_Y}
_instrument.calib_twotheta_offset {FULLPROF_ZERO}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.setup_wavelength_2 {FULLPROF_WAVELENGTH_2}
_instrument.setup_wavelength_2_to_1_ratio {FULLPROF_WAVELENGTH_2_TO_1_RATIO}
_instrument.setup_polarization_coefficient {POLARIZATION_COEFFICIENT}
_instrument.setup_monochromator_twotheta {MONOCHROMATOR_TWOTHETA}
loop_
_linked_structure.structure_id
_linked_structure.scale
lif {2.0 * FULLPROF_SCALE}
""")
experiment.absorption.type = 'cylinder-hewat'
experiment.absorption.mu_r = Parameter(FULLPROF_MU_R)

# %% [markdown]
# ### Build the project and calculate the pattern

# %%
project_lif = Project()
project_lif.structure = structure
project_lif.experiment = experiment
verify.use_reference_grid(project_lif.experiment, x)
project_lif.analysis.calculate()

# %% [markdown]
# ### EasyDiffraction and FullProf

# %%
reference = verify.restrict_to_included(project_lif.experiment, calc_fullprof)
calc_edi = verify.restrict_to_included(
    project_lif.experiment, project_lif.experiment.data.intensity_calc
)
verify.show_pattern_comparison(
    project_lif,
    project_lif.experiment,
    reference=reference,
    candidate=calc_edi,
    reference_label=FULLPROF_LABEL,
)

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=0.10,
        max_deviation_percent=0.10,
        min_intensity_ratio=0.9995,
        max_intensity_ratio=1.0005,
        min_correlation=0.999999,
    ),
)
