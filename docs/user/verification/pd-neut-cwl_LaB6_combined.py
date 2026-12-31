# %% [markdown]
# # LaB6 — powder neutron CW — every correction in one pattern
#
# Lanthanum hexaboride with the 11B isotope, calculated with the TCH pseudo-Voigt peak shape,
# Finger-Cox-Jephcoat asymmetry, preferred orientation, cylinder absorption and anisotropic
# displacements at the same time.
#
# **The reference** is a FullProf pattern calculation of the same model, with no data file and no
# background. Every value below is the one in FullProf's input, and nothing is fitted.
#
# **The asymmetry is the one part that differs.** The two programs integrate the axial divergence
# differently, FullProf with its own quadrature and a cutoff near the peak centre. The second
# comparison leaves the asymmetry out of both, and the two then agree to 0.03 %.

# %%
from edi import ExperimentFactory
from edi import Parameter
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-cwl_lab6_combined'
FULLPROF_PRF_FILE = 'lab6.prf'
FULLPROF_SYMMETRIC_PRF_FILE = 'lab6_symmetric.prf'
FULLPROF_SUM_FILE = 'lab6.sum'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'P m -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 4.156885  # FullProf a
FULLPROF_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical)
    ('La', 'La', 'a', (0.0, 0.0, 0.0), 1.0),
    ('B', '11B', 'f', (0.19978, 0.5, 0.5), 1.0),  # FullProf Additional B11, 6.65 fm
]
FULLPROF_BETAS = {
    # FullProf beta11, beta22, beta33, beta12, beta13, beta23
    'La': (0.00700, 0.00700, 0.00700, 0.0, 0.0, 0.0),
    'B': (0.00450, 0.00900, 0.00900, 0.0, 0.0, 0.0),
}
# Experiment
FULLPROF_SCALE = 141.0701  # FullProf Scale
FULLPROF_WAVELENGTH = 1.622536  # FullProf Lambda
FULLPROF_U = 0.089876  # FullProf U
FULLPROF_V = -0.377516  # FullProf V
FULLPROF_W = 0.476188  # FullProf W
FULLPROF_X = 0.0  # FullProf X
FULLPROF_Y = 0.052654  # FullProf Y
FULLPROF_WDT = 30.0  # FullProf Wdt
FULLPROF_S_L = 0.08  # FullProf S_L
FULLPROF_D_L = 0.08  # FullProf D_L
FULLPROF_MU_R = 0.7  # FullProf muR
FULLPROF_PREF_1 = 1.2  # FullProf Pref1
FULLPROF_PREF_2 = 0.3  # FullProf Pref2
FULLPROF_PR = (0, 0, 1)  # FullProf Pr1 Pr2 Pr3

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
    'name': 'lab6',
    'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
    'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
    'atom_sites': [
        {
            'id': site_id,
            'type_symbol': type_symbol,
            'wyckoff_letter': wyckoff,
            'fract': fract,
            'occupancy': occupancy,
            'adp_type': 'beta',
        }
        for site_id, type_symbol, wyckoff, fract, occupancy in FULLPROF_ATOM_SITES
    ],
    'atom_site_aniso': [
        dict(
            id=site_id,
            **dict(
                zip(
                    ('adp_11', 'adp_22', 'adp_33', 'adp_12', 'adp_13', 'adp_23'),
                    betas,
                    strict=True,
                )
            ),
        )
        for site_id, betas in FULLPROF_BETAS.items()
    ],
})

# %% [markdown]
# ## Define the experiment


# %%
def lab6_project(s_l: float, d_l: float) -> Project:
    """The LaB6 project with this axial divergence, on FullProf's points."""
    experiment = ExperimentFactory.from_cif_str(f"""data_lab6
_edi.schema_version 3
_experiment_type.beam_mode "constant wavelength"
_scattering_source.neutron_scattering_length sears1992
_peak_profile.function cwl_tch_pseudo_voigt_fcj
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_instrument_profile.broad_lorentz_x {FULLPROF_X}
_instrument_profile.broad_lorentz_y {FULLPROF_Y}
_instrument_profile.asym_fcj_sl {s_l}
_instrument_profile.asym_fcj_dl {d_l}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.calib_twotheta_offset 0
loop_
_linked_structure.structure_id
_linked_structure.scale
lab6 {FULLPROF_SCALE}
""")
    experiment.absorption.type = 'cylinder-hewat'
    experiment.absorption.mu_r = Parameter(FULLPROF_MU_R)
    experiment.preferred_orientation.create(
        structure_id='lab6',
        march_r=FULLPROF_PREF_1,
        march_random_fract=FULLPROF_PREF_2,
        index_h=FULLPROF_PR[0],
        index_k=FULLPROF_PR[1],
        index_l=FULLPROF_PR[2],
    )
    project = Project()
    project.structure = structure
    project.experiment = experiment
    verify.use_reference_grid(project.experiment, x)
    return project


project = lab6_project(FULLPROF_S_L, FULLPROF_D_L)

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
# **The two differ, for a known reason.** FullProf integrates the axial-divergence asymmetry with
# its own quadrature and a cutoff near the peak centre. The check below expects this difference and
# stops the notebook when it grows or goes away. Its pins are regression pins, the measured
# differences rounded up.

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    experiment=project.experiment,
    known_discrepancy=True,
    reason=(
        'FullProf integrates the axial-divergence asymmetry with its own quadrature and a cutoff '
        'near the peak centre. Without the asymmetry the two programs agree, as the second '
        'comparison shows.'
    ),
    pins=verify.AgreementTolerances(
        max_profile_difference_percent=2.7,
        max_deviation_percent=2.3,
        min_intensity_ratio=0.9995,
        max_intensity_ratio=1.0005,
        min_correlation=0.9996,
    ),
)

# %% [markdown]
# ## The same model without asymmetry
#
# With S/L = D/L = 0 in both programs, everything else unchanged, the difference disappears. So it
# comes from the asymmetry alone. The limits are regression pins too.

# %%
_, symmetric_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_SYMMETRIC_PRF_FILE,
    None,
    0.0,
)
symmetric = lab6_project(0.0, 0.0)
symmetric.analysis.calculate()
symmetric_reference = verify.restrict_to_included(symmetric.experiment, symmetric_fullprof)
symmetric_edi = verify.restrict_to_included(
    symmetric.experiment, symmetric.experiment.data.intensity_calc
)
verify.show_pattern_comparison(
    symmetric,
    symmetric.experiment,
    reference=symmetric_reference,
    candidate=symmetric_edi,
    reference_label=FULLPROF_LABEL,
)

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', symmetric_reference, symmetric_edi)],
    experiment=symmetric.experiment,
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=0.03,
        max_deviation_percent=0.02,
        min_intensity_ratio=0.9995,
        max_intensity_ratio=1.0005,
        min_correlation=0.9999999,
    ),
)
