# %% [markdown]
# # CeB6 — powder neutron CW — magnetic order with two propagation vectors
#
# CeB6 orders magnetically with k₁ = (¼, ¼, 0) and k₂ = (¼, ¼, ½). The pattern holds only the
# magnetic peaks.
#
# **The reference** is a FullProf pattern calculation at the values of its own fit of the example
# `cedif4rf`, with no data file and no background. Nothing is fitted here.
#
# **The two models are written differently.** FullProf uses four Fourier waves on the cubic cell.
# EasyDiffraction uses the magnetic space group P_abam (BNS 55.360) in the 4a x 4b x 2c cell, with
# one symmetry-mode amplitude for each of the two cerium orbits. FullProf's scale is per cubic
# cell and EasyDiffraction's per magnetic cell, which holds 32 of them, so it is divided by 32².
# A moment of My on an orbit is a mode amplitude of -√8·My.

# %%
from pathlib import Path

from edi import ExperimentFactory
from edi import Parameter
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-cwl_ceb6_two-k'
FULLPROF_PRF_FILE = 'ceb6.prf'
FULLPROF_SUM_FILE = 'ceb6.sum'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

FULLPROF_RX_A = 0.302  # FullProf Rx of CeA1, in Bohr magnetons, on k1
FULLPROF_RX_B = 0.383  # FullProf Rx of CeB1, on k2
FULLPROF_SCALE = 32501.0  # FullProf Scale
FULLPROF_WAVELENGTH = 2.4209  # FullProf Lambda
FULLPROF_ZERO = 0.24656  # FullProf Zero
FULLPROF_U = 6.598657  # FullProf U
FULLPROF_V = -4.804136  # FullProf V
FULLPROF_W = 1.017206  # FullProf W
FULLPROF_SHAPE1 = 0.36018  # FullProf Shape1
FULLPROF_ASY = (0.12733, 0.02564)  # FullProf Asy1 and Asy2
FULLPROF_ASY_LIM = 80.0  # FullProf AsyLim
FULLPROF_MU_R = 0.581  # FullProf muR
FULLPROF_WDT = 6.0  # FullProf Wdt
FULLPROF_EXCLUDED_REGIONS = [  # FullProf Excluded regions
    (0, 6),
    (33.5, 35),
    (48.5, 50),
    (60.3, 62),
    (64, 180),
]

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    None,
    0.0,
)

# %% [markdown]
# ## Load the magnetic structure
#
# The structure is the example project's, with the two amplitudes at FullProf's moments.

# %%
ROOT = Path(verify.bundled_reference_dir()).parents[2]
STRUCTURE_FILE = 'docs/user/cli/pd-neut-cwl_ceb6-d20/project/structures/ceb6_55_360.edi'
structure = StructureFactory.from_cif_str((ROOT / STRUCTURE_FILE).read_text(encoding='utf-8'))
modes = [
    parameter
    for parameter in structure.parameters
    if parameter.name == 'value' and parameter.units == 'bohr_magnetons'
]
for mode, moment in zip(modes, (FULLPROF_RX_A, FULLPROF_RX_B), strict=True):
    mode.value = -(8**0.5) * moment

# %% [markdown]
# ## Define the experiment

# %%
asy_1, asy_2 = FULLPROF_ASY
excluded_rows = '\n'.join(
    f'{index} {start} {end}'
    for index, (start, end) in enumerate(FULLPROF_EXCLUDED_REGIONS, start=1)
)
experiment = ExperimentFactory.from_cif_str(f"""data_ceb6
_edi.schema_version 3
_experiment_type.beam_mode "constant wavelength"
_peak_profile.function cwl_pseudo_voigt_berar_baldinozzi
_peak_profile.cutoff_widths {FULLPROF_WDT}
_peak_profile.mixing_eta_0 {FULLPROF_SHAPE1}
_peak_profile.mixing_eta_1 0
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_instrument_profile.asym_bb_a0 {-asy_1 - 3 * asy_2}
_instrument_profile.asym_bb_b0 {-asy_2}
_instrument_profile.asym_bb_a1 0
_instrument_profile.asym_bb_b1 0
_instrument_profile.asym_bb_limit {FULLPROF_ASY_LIM}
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
ceb6_55_360 {FULLPROF_SCALE / 32**2}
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
# **Agreement is close, not exact.** FullProf's Ce³⁺ form factor (`JCE3`) falls off a little faster
# than the ⟨j0⟩ EasyDiffraction uses, by up to 1.6 % at these angles. The peaks therefore differ by
# under 1 % at low angle and by about 3 % at 57°. The limits are
# regression pins, the measured differences rounded up: they notice a change, and do not say how
# good the agreement has to be.

# %%
verify.assert_patterns_agree(
    [(f'{verify.engine_label("crysta")} vs {FULLPROF_LABEL}', reference, calc_edi)],
    experiment=project.experiment,
    tolerances=verify.AgreementTolerances(
        max_profile_difference_percent=1.4,
        max_deviation_percent=1.0,
        min_intensity_ratio=0.985,
        max_intensity_ratio=1.015,
        min_correlation=0.99995,
    ),
)
