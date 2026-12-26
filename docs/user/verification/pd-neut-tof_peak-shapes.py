# %% [markdown]
# # Powder neutron TOF — the pseudo-Voigt and Jorgensen peak shapes
#
# The two time-of-flight peak shapes that the silicon page with the Jorgensen-Von Dreele profile
# does not use: a pseudo-Voigt without exponentials, on ferrite, and back-to-back exponentials
# convolved with a Gaussian, on silicon.
#
# **The references** are FullProf calculations with every parameter fixed. Every value below is
# the one in FullProf's input, and nothing is fitted.

# %%
from edi import ExperimentFactory
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Pseudo-Voigt, ferrite
#
# Ferrite on a 90° bank, with the pseudo-Voigt and no exponentials (FullProf Npr 7).

# %% [markdown]
# ### Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-tof_fe_pseudo-voigt'
FULLPROF_PRF_FILE = 'fe_1.prf'
FULLPROF_SUM_FILE = 'fe.sum'
FULLPROF_BAC_FILE = 'fe_1.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'I m -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 2.886  # FullProf a
FULLPROF_FE_FRACT = (0.0, 0.0, 0.0)  # FullProf X, Y, Z
FULLPROF_FE_ADP_ISO = 1.71513  # FullProf Biso
# Experiment
FULLPROF_ZERO = -10.29183  # FullProf Zero
FULLPROF_SCALE = 401.4629  # FullProf Scale
FULLPROF_TWOTHETA_BANK = 90.0  # FullProf 2ThetaBank
FULLPROF_DTT1 = 54902.18750  # FullProf Dtt1
FULLPROF_DTT2 = 0.0  # FullProf Dtt2
FULLPROF_SIGMA_0 = 893.6397  # FullProf Sigma-0
FULLPROF_SIGMA_1 = 1283.6387  # FullProf Sigma-1
FULLPROF_SIGMA_2 = 311.7041  # FullProf Sigma-2
FULLPROF_GAMMA_0 = 5.0330  # FullProf Gamma-0
FULLPROF_GAMMA_1 = 0.0  # FullProf Gamma-1
FULLPROF_GAMMA_2 = 0.0  # FullProf Gamma-2
FULLPROF_WDT = 12.0  # FullProf Wdt
FULLPROF_EXCLUDED_REGIONS = [(20000.0, 40000.0), (130000.0, 180000.0)]  # FullProf Excluded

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
    'name': 'fe',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
    'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
    'atom_sites': [
        {
            'id': 'Fe',
            'type_symbol': 'Fe',
            'wyckoff_letter': 'a',
            'fract': FULLPROF_FE_FRACT,
            'adp_iso': FULLPROF_FE_ADP_ISO,
        },
    ],
})

# %% [markdown]
# ### Define the experiment
#
# The neutron experiment, with its scattering-length source, as project-file text.

# %%
excluded_rows = '\n'.join(
    f'{index} {start} {end}'
    for index, (start, end) in enumerate(FULLPROF_EXCLUDED_REGIONS, start=1)
)
experiment = ExperimentFactory.from_cif_str(f"""data_fe
_edi.schema_version 3
_scattering_source.neutron_scattering_length sears1992
_peak_profile.function tof_pseudo_voigt
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument_profile.broad_gauss_sigma_0 {FULLPROF_SIGMA_0}
_instrument_profile.broad_gauss_sigma_1 {FULLPROF_SIGMA_1}
_instrument_profile.broad_gauss_sigma_2 {FULLPROF_SIGMA_2}
_instrument_profile.broad_lorentz_gamma_0 {FULLPROF_GAMMA_0}
_instrument_profile.broad_lorentz_gamma_1 {FULLPROF_GAMMA_1}
_instrument_profile.broad_lorentz_gamma_2 {FULLPROF_GAMMA_2}
_instrument.calib_d_to_tof_offset {FULLPROF_ZERO}
_instrument.calib_d_to_tof_linear {FULLPROF_DTT1}
_instrument.calib_d_to_tof_quadratic {FULLPROF_DTT2}
_instrument.setup_twotheta_bank {FULLPROF_TWOTHETA_BANK}
loop_
_excluded_region.id
_excluded_region.start
_excluded_region.end
{excluded_rows}
loop_
_linked_structure.structure_id
_linked_structure.scale
fe {FULLPROF_SCALE}
""")

# %% [markdown]
# ### Build the project

# %%
project_fe = Project()
project_fe.structure = structure
project_fe.experiment = experiment
verify.use_reference_grid(project_fe.experiment, x)

# %% [markdown]
# ### Calculate the pattern

# %%
project_fe.analysis.calculate()

# %% [markdown]
# ### EasyDiffraction and FullProf

# %%
reference = verify.restrict_to_included(project_fe.experiment, calc_fullprof)
calc_edi = verify.restrict_to_included(
    project_fe.experiment, project_fe.experiment.data.intensity_calc
)
verify.show_pattern_comparison(
    project_fe,
    project_fe.experiment,
    reference=reference,
    candidate=calc_edi,
    reference_label=FULLPROF_LABEL,
)

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    experiment=project_fe.experiment,
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=0.05,
        max_deviation_percent=0.05,
        min_intensity_ratio=0.9998,
        max_intensity_ratio=1.0004,
        min_correlation=0.9999999,
    ),
)

# %% [markdown]
# ## Jorgensen, silicon
#
# Silicon on a backscattering bank, with exponentials and a Gaussian (FullProf Npr 9 without the
# Lorentzian terms).

# %% [markdown]
# ### Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-tof_si-sepd_jorgensen'
FULLPROF_PRF_FILE = 'arg_si.prf'
FULLPROF_SUM_FILE = 'arg_si.sum'
FULLPROF_BAC_FILE = 'arg_si.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'F d -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 5.432382  # FullProf a
FULLPROF_SI_ATOM = 'Si'  # FullProf Atom
FULLPROF_SI_TYPE = 'Si'  # FullProf Typ
FULLPROF_SI_FRACT = (0.125, 0.125, 0.125)  # FullProf X, Y, Z
FULLPROF_SI_ADP_ISO = 0.54095  # FullProf Biso

# Experiment
FULLPROF_ZERO = -8.56733  # FullProf Zero
FULLPROF_SCALE = 381.3153  # FullProf Scale
FULLPROF_TWOTHETA_BANK = 144.845  # FullProf 2ThetaBank
FULLPROF_DTT1 = 7476.91016  # FullProf Dtt1
FULLPROF_DTT2 = -1.54  # FullProf Dtt2
FULLPROF_SIGMA_0 = 5.0790  # FullProf Sigma-0
FULLPROF_SIGMA_1 = 29.6492  # FullProf Sigma-1
FULLPROF_SIGMA_2 = 0.0  # FullProf Sigma-2
FULLPROF_ALPHA_0 = 0.0  # FullProf alph0
FULLPROF_ALPHA_1 = 0.235422  # FullProf alph1
FULLPROF_BETA_0 = 0.038020  # FullProf beta0
FULLPROF_BETA_1 = 0.010902  # FullProf beta1
FULLPROF_WDT = 30.0  # FullProf Wdt
FULLPROF_EXCLUDED_REGIONS = [(0, 5000), (10000, 100000)]  # FullProf Excluded regions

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
    'name': 'si',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP, 'coord_system_code': '2'},
    'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
    'atom_sites': [
        {
            'id': FULLPROF_SI_ATOM,
            'type_symbol': FULLPROF_SI_TYPE,
            'wyckoff_letter': 'a',
            'fract': FULLPROF_SI_FRACT,
            'adp_iso': FULLPROF_SI_ADP_ISO,
        },
    ],
})

# %% [markdown]
# ### Define the experiment

# %%
experiment = ExperimentFactory.from_dict({
    'name': 'si',
    'peak_profile': {
        'function': 'tof_jorgensen',
        'cutoff_widths': FULLPROF_WDT,
    },
    'instrument_profile': {
        'broad_gauss_sigma_0': FULLPROF_SIGMA_0,
        'broad_gauss_sigma_1': FULLPROF_SIGMA_1,
        'broad_gauss_sigma_2': FULLPROF_SIGMA_2,
        'rise_alpha_0': FULLPROF_ALPHA_0,
        'rise_alpha_1': FULLPROF_ALPHA_1,
        'decay_beta_0': FULLPROF_BETA_0,
        'decay_beta_1': FULLPROF_BETA_1,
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
# ### Build the project

# %%
project_si = Project()
project_si.structure = structure
project_si.experiment = experiment
verify.use_reference_grid(project_si.experiment, x)

# %% [markdown]
# ### Calculate the pattern

# %%
project_si.analysis.calculate()

# %% [markdown]
# ### EasyDiffraction and FullProf

# %%
reference = verify.restrict_to_included(project_si.experiment, calc_fullprof)
calc_edi = verify.restrict_to_included(
    project_si.experiment, project_si.experiment.data.intensity_calc
)
verify.show_pattern_comparison(
    project_si,
    project_si.experiment,
    reference=reference,
    candidate=calc_edi,
    reference_label=FULLPROF_LABEL,
)

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    experiment=project_si.experiment,
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=0.19,
        max_deviation_percent=0.12,
        min_intensity_ratio=0.99933,
        max_intensity_ratio=1.00067,
        min_correlation=0.99999928,
    ),
)
