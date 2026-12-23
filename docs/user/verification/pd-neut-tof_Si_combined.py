# %% [markdown]
# # Si — powder neutron TOF — Jorgensen-Von Dreele with size and strain
#
# Silicon on a backscattering bank, with back-to-back exponentials convolved with a pseudo-Voigt,
# isotropic size and strain broadening of both the Gaussian and the Lorentzian width, a quadratic
# d-to-TOF calibration and two excluded regions inside the pattern.
#
# **The reference** is a FullProf pattern calculation of the same model, with no data file and no
# background. Every value below is the one in FullProf's input, and nothing is fitted. FullProf
# has the size and strain terms as parameters of their own, as EasyDiffraction does.

# %%
from edi import ExperimentFactory
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-tof_si_combined'
FULLPROF_PRF_FILE = 'si.prf'
FULLPROF_SUM_FILE = 'si.sum'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'F d -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 5.431342  # FullProf a
FULLPROF_SI_FRACT = (0.125, 0.125, 0.125)  # FullProf X, Y, Z
FULLPROF_SI_ADP_ISO = 0.52448  # FullProf Biso
# Experiment
FULLPROF_ZERO = -9.18766  # FullProf Zero
FULLPROF_SCALE = 388.8488  # FullProf Scale
FULLPROF_TWOTHETA_BANK = 144.845  # FullProf 2ThetaBank
FULLPROF_DTT1 = 7476.91016  # FullProf Dtt1
FULLPROF_DTT2 = -1.54  # FullProf Dtt2
FULLPROF_SIGMA_0 = 3.5544  # FullProf Sigma-0
FULLPROF_SIGMA_1 = 33.0419  # FullProf Sigma-1
FULLPROF_SIGMA_2 = 0.0  # FullProf Sigma-2
FULLPROF_GAMMA_0 = 0.0  # FullProf Gamma-0
FULLPROF_GAMMA_1 = 2.5430  # FullProf Gamma-1
FULLPROF_GAMMA_2 = 0.0  # FullProf Gamma-2
FULLPROF_ISO_GSTRAIN = 5.0  # FullProf Iso-GStrain
FULLPROF_ISO_GSIZE = 20.0  # FullProf Iso-GSize
FULLPROF_ISO_LORSTRAIN = 1.0  # FullProf Iso-LorStrain
FULLPROF_ISO_LORSIZE = 2.0  # FullProf Iso-LorSize
FULLPROF_ALPHA_0 = 0.0  # FullProf alph0
FULLPROF_ALPHA_1 = 0.597100  # FullProf alph1
FULLPROF_BETA_0 = 0.042210  # FullProf beta0
FULLPROF_BETA_1 = 0.009460  # FullProf beta1
FULLPROF_WDT = 30.0  # FullProf Wdt
# FullProf's Excluded regions, less the first one, 0 to 3000: its output starts with a calculated
# point at 3000, which is compared.
FULLPROF_EXCLUDED_REGIONS = [(9000, 10000), (16000, 18000), (29000, 40000)]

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
    'name': 'si',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP, 'coord_system_code': '2'},
    'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
    'atom_sites': [
        {
            'id': 'Si',
            'type_symbol': 'Si',
            'wyckoff_letter': 'a',
            'fract': FULLPROF_SI_FRACT,
            'adp_iso': FULLPROF_SI_ADP_ISO,
        },
    ],
})

# %% [markdown]
# ## Define the experiment

# %%
experiment = ExperimentFactory.from_dict({
    'name': 'si',
    'peak_profile': {
        'function': 'tof_jorgensen_von_dreele',
        'cutoff_widths': FULLPROF_WDT,
    },
    'instrument_profile': {
        'broad_gauss_sigma_0': FULLPROF_SIGMA_0,
        'broad_gauss_sigma_1': FULLPROF_SIGMA_1,
        'broad_gauss_sigma_2': FULLPROF_SIGMA_2,
        'broad_lorentz_gamma_0': FULLPROF_GAMMA_0,
        'broad_lorentz_gamma_1': FULLPROF_GAMMA_1,
        'broad_lorentz_gamma_2': FULLPROF_GAMMA_2,
        'rise_alpha_0': FULLPROF_ALPHA_0,
        'rise_alpha_1': FULLPROF_ALPHA_1,
        'decay_beta_0': FULLPROF_BETA_0,
        'decay_beta_1': FULLPROF_BETA_1,
    },
    'microstructure': {
        'size_gauss': FULLPROF_ISO_GSIZE,
        'strain_gauss': FULLPROF_ISO_GSTRAIN,
        'size_lorentz': FULLPROF_ISO_LORSIZE,
        'strain_lorentz': FULLPROF_ISO_LORSTRAIN,
    },
    'instrument': {
        'calib_d_to_tof_offset': FULLPROF_ZERO,
        'calib_d_to_tof_linear': FULLPROF_DTT1,
        'calib_d_to_tof_quadratic': FULLPROF_DTT2,
        'setup_twotheta_bank': FULLPROF_TWOTHETA_BANK,
    },
    'linked_structure': {'scale': FULLPROF_SCALE},
    'excluded_regions': FULLPROF_EXCLUDED_REGIONS,
})

# %% [markdown]
# ## Build the project

# %%
project = Project()
project.structure = structure
project.experiment = experiment
verify.use_reference_grid(project.experiment, x)

# %% [markdown]
# ## Calculate the pattern

# %%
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
        max_profile_difference_percent=0.08,
        max_deviation_percent=0.08,
        min_intensity_ratio=0.9985,
        max_intensity_ratio=1.0015,
        min_correlation=0.9999999,
    ),
)
