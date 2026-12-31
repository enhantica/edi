# %% [markdown]
# # YAlO3 and Al2O3 — powder neutron CW — two phases
#
# Two phases in one pattern, YAlO3 (`P b n m`) and corundum Al2O3 (`R -3 c`), with one
# pseudo-Voigt peak shape and Bérar-Baldinozzi asymmetry for both. Constraints tie the isotropic
# displacements, one value for the metal sites of both phases and one for the oxygen sites.
#
# **The reference** is a FullProf pattern calculation of the same model, with no data file and no
# background. Every value below is the one in FullProf's input, and nothing is fitted.
#
# **FullProf's asymmetry coefficients mean something else.** FullProf counts the distance from the
# peak centre with the opposite sign and uses another second function. Its Asy1 to Asy4 therefore
# enter here as `(-Asy1 - 3·Asy2, -Asy2, -Asy3 - 3·Asy4, -Asy4)`. This conversion was worked out
# from FullProf's calculated patterns.

# %%
from edi import ExperimentFactory
from edi import Parameter
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-cwl_yalo3-al2o3_combined'
FULLPROF_PRF_FILE = 'yap.prf'
FULLPROF_SUM_FILE = 'yap.sum'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Structures
FULLPROF_BISO_METAL = 0.35  # FullProf Biso of Y, Al and Al1
FULLPROF_BISO_OXYGEN = 0.50  # FullProf Biso of every oxygen
FULLPROF_YALO3_CELL = (5.172408, 5.326584, 7.360837)  # FullProf a, b, c
FULLPROF_YALO3_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z)
    ('Y', 'Y', 'c', (0.01244, 0.55407, 0.25)),
    ('Al', 'Al', 'a', (0.0, 0.0, 0.0)),
    ('O1', 'O', 'c', (-0.08383, -0.02195, 0.25)),
    ('O2', 'O', 'd', (0.20466, 0.29482, 0.04427)),
]
FULLPROF_AL2O3_CELL = (4.756742, 12.972623)  # FullProf a, c
FULLPROF_AL2O3_ATOM_SITES = [
    ('Al1', 'Al', 'c', (0.0, 0.0, 0.35220)),
    ('O1', 'O', 'e', (0.30630, 0.0, 0.25)),
]
# Experiment
FULLPROF_SCALE_YALO3 = 27.89635  # FullProf Scale
FULLPROF_SCALE_AL2O3 = 6.0  # FullProf Scale
FULLPROF_WAVELENGTH = 1.54816  # FullProf Lambda
FULLPROF_U = 0.039022  # FullProf U
FULLPROF_V = -0.046368  # FullProf V
FULLPROF_W = 0.105952  # FullProf W
FULLPROF_SHAPE1 = 0.12526  # FullProf Shape1
FULLPROF_X = 0.0  # FullProf X
FULLPROF_ASY = (0.21387, 0.00220, -0.27286, 0.05753)  # FullProf Asy1 to Asy4
FULLPROF_ASY_LIM = 180.0  # FullProf AsyLim
FULLPROF_WDT = 48.0  # FullProf Wdt

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    None,
    0.0,
)

# %% [markdown]
# ## Define the two structures


# %%
def atom_sites(rows: list) -> list[dict]:
    """The sites, each with a displacement that the constraints below replace."""
    return [
        {
            'id': site_id,
            'type_symbol': type_symbol,
            'wyckoff_letter': wyckoff,
            'fract': fract,
            'adp_iso': 1.0,
        }
        for site_id, type_symbol, wyckoff, fract in rows
    ]


length_a, length_b, length_c = FULLPROF_YALO3_CELL
yalo3 = StructureFactory.from_dict({
    'name': 'yalo3',
    'space_group': {'name_h_m': 'P b n m'},
    'cell': {'length_a': length_a, 'length_b': length_b, 'length_c': length_c},
    'atom_sites': atom_sites(FULLPROF_YALO3_ATOM_SITES),
})
length_a, length_c = FULLPROF_AL2O3_CELL
al2o3 = StructureFactory.from_dict({
    'name': 'al2o3',
    'space_group': {'name_h_m': 'R -3 c', 'coord_system_code': 'h'},
    'cell': {'length_a': length_a, 'length_c': length_c},
    'atom_sites': atom_sites(FULLPROF_AL2O3_ATOM_SITES),
})

# %% [markdown]
# ## Define the experiment

# %%
asy_1, asy_2, asy_3, asy_4 = FULLPROF_ASY
experiment = ExperimentFactory.from_cif_str(f"""data_two_phases
_edi.schema_version 3
_experiment_type.beam_mode "constant wavelength"
_scattering_source.neutron_scattering_length sears1992
_peak_profile.function cwl_pseudo_voigt_berar_baldinozzi
_peak_profile.cutoff_widths {FULLPROF_WDT}
_peak_profile.mixing_eta_0 {FULLPROF_SHAPE1}
_peak_profile.mixing_eta_1 {FULLPROF_X}
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_instrument_profile.asym_bb_a0 {-asy_1 - 3 * asy_2}
_instrument_profile.asym_bb_b0 {-asy_2}
_instrument_profile.asym_bb_a1 {-asy_3 - 3 * asy_4}
_instrument_profile.asym_bb_b1 {-asy_4}
_instrument_profile.asym_bb_limit {FULLPROF_ASY_LIM}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.calib_twotheta_offset 0
loop_
_linked_structure.structure_id
_linked_structure.scale
yalo3 {FULLPROF_SCALE_YALO3}
al2o3 {FULLPROF_SCALE_AL2O3}
""")

# %% [markdown]
# ## Build the project and tie the displacements

# %%
project = Project()
project.structure = yalo3
project.structures.add(al2o3)
yalo3 = project.structures['yalo3']
al2o3 = project.structures['al2o3']
project.experiment = experiment
verify.use_reference_grid(project.experiment, x)

sites = {
    'Y': yalo3.atom_sites['Y'],
    'Al': yalo3.atom_sites['Al'],
    'O1': yalo3.atom_sites['O1'],
    'O2': yalo3.atom_sites['O2'],
    'Al_c': al2o3.atom_sites['Al1'],
    'O_c': al2o3.atom_sites['O1'],
}
sites['Y'].adp_iso = Parameter(FULLPROF_BISO_METAL)
sites['O1'].adp_iso = Parameter(FULLPROF_BISO_OXYGEN)
for name, site in sites.items():
    project.analysis.aliases.create(id=f'biso_{name}', param=site.adp_iso)
ties = {'Al': 'Y', 'Al_c': 'Y', 'O2': 'O1', 'O_c': 'O1'}
for number, (name, source) in enumerate(ties.items(), start=1):
    project.analysis.constraints.create(id=str(number), expression=f'biso_{name} = biso_{source}')

# %% [markdown]
# ## Check the ties
#
# Another value on the two free sites must reach the four tied ones.

# %%
for metal, oxygen in ((0.6, 0.9), (FULLPROF_BISO_METAL, FULLPROF_BISO_OXYGEN)):
    sites['Y'].adp_iso.value = metal
    sites['O1'].adp_iso.value = oxygen
    project.analysis.calculate()
    for name, source in ties.items():
        tied, free = sites[name].adp_iso, sites[source].adp_iso
        print(f'{name} {tied.value:.2f} from {source} {free.value:.2f}')
        if not tied.user_constrained or tied.value != free.value:
            raise AssertionError(f'{name} does not follow {source}')

# %% [markdown]
# The last round used FullProf's values, so the pattern compared below is the tied one.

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
        max_profile_difference_percent=0.01,
        max_deviation_percent=0.01,
        min_intensity_ratio=0.9998,
        max_intensity_ratio=1.0002,
        min_correlation=0.99999999,
    ),
)
