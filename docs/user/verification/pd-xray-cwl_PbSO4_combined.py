# %% [markdown]
# # PbSO4 — powder X-ray CW — every correction in one pattern
#
# Anglesite on a laboratory diffractometer: the Cu K-alpha doublet, a monochromator, the X-ray form
# factors and anomalous dispersion, cylinder absorption and asymmetric peaks at the same time. The
# structure is the one of the X-ray Rietveld round robin (R. J. Hill, J. Appl. Cryst. 25, 589
# (1992)).
#
# **The reference** is a FullProf pattern calculation of the same model, with no data file and no
# background. Every value below is the one in FullProf's input, and nothing is fitted.
#
# **Polarization.** For characteristic radiation FullProf multiplies the Lorentz factor by
# `1 + Cthm cos²(2θ)`. That is twice `P = 1 - K + K cos²(2θ_m) cos²(2θ)` at `K = 0.5` and
# `2θ_m = acos(√Cthm)`, so the pattern uses `K = 0.5` and twice FullProf's scale.
#
# **Asymmetry.** FullProf's four Bérar-Baldinozzi coefficients use another combination of the same
# two angular functions, so they are converted. The coefficients are those of the YAlO3 and Al2O3
# page: the round robin's own were fitted with another peak shape, and with this one they make some
# calculated peaks negative above 145°.

# %%
from edi import ExperimentFactory
from edi import Parameter
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-xray-cwl_pbso4_combined'
FULLPROF_PRF_FILE = 'pbso4.prf'
FULLPROF_SUM_FILE = 'pbso4.sum'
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
FULLPROF_SCALE = 0.0004703142  # FullProf Scale
FULLPROF_WAVELENGTH = 1.540560  # FullProf Lambda1
FULLPROF_WAVELENGTH_2 = 1.544400  # FullProf Lambda2
FULLPROF_WAVELENGTH_2_TO_1_RATIO = 0.5  # FullProf Ratio
FULLPROF_CTHM = 0.8  # FullProf Cthm = cos^2(2theta_m)
POLARIZATION_COEFFICIENT = 0.5  # characteristic radiation (FullProf Ilo = 0)
MONOCHROMATOR_TWOTHETA = 26.5650511771  # acos(sqrt(Cthm)) in degrees
FULLPROF_U = 0.065374  # FullProf U
FULLPROF_V = -0.102354  # FullProf V
FULLPROF_W = 0.047897  # FullProf W
FULLPROF_SHAPE1 = 0.625  # FullProf Shape1
FULLPROF_X = 0.0  # FullProf X
FULLPROF_WDT = 48.0  # FullProf Wdt
FULLPROF_ASY = (0.21387, 0.00220, -0.27286, 0.05753)  # FullProf Asy1 to Asy4
FULLPROF_ASY_LIM = 160.0  # FullProf AsyLim
FULLPROF_MU_R = 0.9  # FullProf muR

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    None,
    0.0,
)

# %% [markdown]
# ## Define the structure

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
# ## Define the experiment

# %%
asy_1, asy_2, asy_3, asy_4 = FULLPROF_ASY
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
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_peak_profile.mixing_eta_0 {FULLPROF_SHAPE1}
_peak_profile.mixing_eta_1 {FULLPROF_X}
_instrument_profile.asym_bb_a0 {-asy_1 - 3 * asy_2}
_instrument_profile.asym_bb_b0 {-asy_2}
_instrument_profile.asym_bb_a1 {-asy_3 - 3 * asy_4}
_instrument_profile.asym_bb_b1 {-asy_4}
_instrument_profile.asym_bb_limit {FULLPROF_ASY_LIM}
_instrument.calib_twotheta_offset 0
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.setup_wavelength_2 {FULLPROF_WAVELENGTH_2}
_instrument.setup_wavelength_2_to_1_ratio {FULLPROF_WAVELENGTH_2_TO_1_RATIO}
_instrument.setup_polarization_coefficient {POLARIZATION_COEFFICIENT}
_instrument.setup_monochromator_twotheta {MONOCHROMATOR_TWOTHETA}
loop_
_linked_structure.structure_id
_linked_structure.scale
pbso4 {2.0 * FULLPROF_SCALE}
""")
experiment.absorption.type = 'cylinder-hewat'
experiment.absorption.mu_r = Parameter(FULLPROF_MU_R)

# %% [markdown]
# ## Build the project and calculate the pattern

# %%
project = Project()
project.structure = structure
project.experiment = experiment
verify.use_reference_grid(project.experiment, x)
project.analysis.calculate()

# %% [markdown]
# ## EasyDiffraction and FullProf

# %%
reference = verify.restrict_to_included(project.experiment, calc_fullprof)
calc_edi = verify.restrict_to_included(project.experiment, project.experiment.data.intensity_calc)
verify.show_pattern_comparison(
    project,
    project.experiment,
    reference=reference,
    candidate=calc_edi,
    reference_label=FULLPROF_LABEL,
)

# %% [markdown]
# The limits are
# regression pins, the measured differences rounded up: they notice a change, and do not say how
# good the agreement has to be.

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    experiment=project.experiment,
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=0.03,
        max_deviation_percent=0.01,
        min_intensity_ratio=0.9995,
        max_intensity_ratio=1.0005,
        min_correlation=0.9999999,
    ),
)
