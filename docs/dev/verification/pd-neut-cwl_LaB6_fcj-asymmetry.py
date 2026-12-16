# %% [markdown]
# # LaB6 — powder neutron CW — FCJ asymmetry
#
# Verifies the LaB6 baseline with only the **Finger-Cox-Jephcoat axial-divergence
# asymmetry** enabled (`cwl_tch_pseudo_voigt_fcj`, `S_L` = `D_L` = 0.08 — the FullProf
# reference's own values, fixed, as nothing fits them).
#
# **Continuous FCJ.** Crysta integrates in the axial offset with positive weights on both
# sides of 90°. The FullProf reference uses its own quadrature, including the cutoff near
# the centre. Crysta ADR-0110 measures the resulting difference at these fixed parameters.
#
# **Scattering table.** Sears (1992), declared as on the basic page (`sears1992`).
#
# **Parity envelope.** ADR-0110 records 2.43% relative L2 and 2.03% of the reference
# peak maximum. Allow one unit of the displayed precision in each bound.

# %%
from edi import ExperimentFactory
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-cwl_lab6-echidna_fcj-asymmetry'
FULLPROF_PRF_FILE = 'ECH0030684_LaB6_1p622A_fcj.prf'
FULLPROF_SUM_FILE = 'ECH0030684_LaB6_1p622A_fcj.sum'
FULLPROF_BAC_FILE = 'ECH0030684_LaB6_1p622A_fcj.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structure
FULLPROF_SPACE_GROUP = 'P m -3 m'  # FullProf Space group symbol
FULLPROF_CELL_LENGTH_A = 4.156885  # FullProf a
FULLPROF_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical), Biso
    ('La', 'La', 'a', (0.0, 0.0, 0.0), 1.0, 0.25812),
    ('B', 'B', 'f', (0.19972, 0.5, 0.5), 1.0, 0.11925),
]
# Experiment
FULLPROF_ZERO = -0.45778  # FullProf Zero
FULLPROF_SCALE = 42.98374  # FullProf Scale
FULLPROF_WAVELENGTH = 1.623899  # FullProf Lambda
FULLPROF_U = 0.143431  # FullProf U
FULLPROF_V = -0.523140  # FullProf V
FULLPROF_W = 0.590412  # FullProf W
FULLPROF_X = 0.0  # FullProf X
FULLPROF_Y = 0.054515  # FullProf Y
FULLPROF_WDT = 12.0  # FullProf Wdt
FULLPROF_S_L = 0.08  # FullProf S_L
FULLPROF_D_L = 0.08  # FullProf D_L
FULLPROF_EXCLUDED_REGIONS = [(0.0, 10.0), (164.0, 180.0)]  # FullProf Excluded regions

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    FULLPROF_BAC_FILE,
    FULLPROF_ZERO,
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
            'adp_iso': adp_iso,
        }
        for site_id, type_symbol, wyckoff, fract, occupancy, adp_iso in FULLPROF_ATOM_SITES
    ],
})

# %% [markdown]
# ## Define the experiment
#
# The neutron experiment, with its scattering-length source, as project-file text.

# %%
excluded_rows = '\n'.join(
    f'{index} {start} {end}'
    for index, (start, end) in enumerate(FULLPROF_EXCLUDED_REGIONS, start=1)
)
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
_instrument_profile.asym_fcj_sl {FULLPROF_S_L}
_instrument_profile.asym_fcj_dl {FULLPROF_D_L}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.calib_twotheta_offset {FULLPROF_ZERO}
loop_
_excluded_region.id
_excluded_region.start
_excluded_region.end
{excluded_rows}
loop_
_linked_structure.structure_id
_linked_structure.scale
lab6 {FULLPROF_SCALE}
""")

# %% [markdown]
# ## Build the project

# %%
project = Project()
project.structure = structure
project.experiment = experiment
verify.set_reference_as_measured(project.experiment, x, calc_fullprof)

# %% [markdown]
# ## Calculate the pattern

# %%
project.analysis.calculate()

# %% [markdown]
# ## edi-crysta VS FullProf

# %%
calc_ed_crysta = verify.restrict_to_included(
    project.experiment,
    project.experiment.data.intensity_calc,
)
LABEL_ED_CRYSTA = verify.engine_label('crysta')

verify.show_pattern_comparison(
    project,
    project.experiment,
    reference=calc_fullprof,
    candidate=calc_ed_crysta,
    reference_label=FULLPROF_LABEL,
    candidate_label='EasyDiffraction',
)

# %%
verify.assert_patterns_agree(
    [
        (
            f'{LABEL_ED_CRYSTA} vs {FULLPROF_LABEL}',
            verify.restrict_to_included(project.experiment, calc_fullprof),
            calc_ed_crysta,
        ),
    ],
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=2.44,
        max_deviation_percent=2.04,
        min_intensity_ratio=0.9993,
        max_intensity_ratio=1.0007,
        min_correlation=0.999,
    ),
)
