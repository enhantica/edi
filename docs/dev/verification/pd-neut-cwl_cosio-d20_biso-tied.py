# %% [markdown]
# # Co2SiO4 — powder neutron CW — Co Biso tied by a constraint
#
# Co2SiO4 (D20, ILL, 497 K) with the isotropic displacement parameters of Co1 and
# Co2 refined as one parameter. FullProf ties them with a shared codeword; edi declares
# two aliases and the constraint `biso_Co2 = biso_Co1`, as diffraction-lib's CoSiO
# tutorial does.
#
# FullProf's converged values, every parameter fixed, with Co1 and Co2 at the one Biso
# FullProf gives them, calculated here and compared with FullProf's calculated profile.

# %%


from edi import ExperimentFactory
from edi import Project
from edi import StructureFactory
from edi import verification as verify

# %% [markdown]
# ## Load the FullProf reference

# %%
FULLPROF_PROJECT_DIR = 'pd-neut-cwl_cosio-d20_biso-tied'
FULLPROF_PRF_FILE = 'cosio.prf'
FULLPROF_SUM_FILE = 'cosio.sum'
FULLPROF_BAC_FILE = 'cosio.bac'
FULLPROF_LABEL = verify.fullprof_label(FULLPROF_PROJECT_DIR, FULLPROF_SUM_FILE)

# Shared by both checks
FULLPROF_SPACE_GROUP = 'P n m a'  # FullProf Space group symbol
FULLPROF_WAVELENGTH = 1.87  # FullProf Lambda
FULLPROF_WDT = 8.0  # FullProf Wdt
FULLPROF_EXCLUDED_REGIONS = [(0.0, 8.0), (150.0, 180.0)]  # FullProf Excluded regions

# The fixed twin: the tied fit's converged values (the verification .pcr)
TWIN_ZERO = 0.29052  # FullProf Zero
TWIN_SCALE = 1.294665  # FullProf Scale
TWIN_UVWXY = (0.231446, -0.517217, 0.376236, 0.0, 0.010994)  # FullProf U V W X Y
TWIN_CELL = (10.335916, 6.029712, 4.797578)  # FullProf a b c
TWIN_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical), Biso
    ('Co1', 'Co', 'a', (0.0, 0.0, 0.0), 1.0, 0.67350),
    ('Co2', 'Co', 'c', (0.28089, 0.25, 0.98242), 1.0, 0.67350),
    ('Si', 'Si', 'c', (0.09411, 0.25, 0.42981), 1.0, 0.66774),
    ('O1', 'O', 'c', (0.09066, 0.25, 0.76958), 1.0, 1.11432),
    ('O2', 'O', 'c', (0.44876, 0.25, 0.21563), 1.0, 1.10683),
    ('O3', 'O', 'd', (0.16404, 0.03218, 0.28000), 1.0, 1.32391),
]

x, calc_fullprof = verify.load_fullprof_calc_profile(
    FULLPROF_PROJECT_DIR,
    FULLPROF_PRF_FILE,
    FULLPROF_BAC_FILE,
    TWIN_ZERO,
)

# %% [markdown]
# ## The model, shared by both checks


# %%
def build_structure(cell: tuple, sites: list) -> object:
    """The Co2SiO4 structure at the given cell and sites."""
    return StructureFactory.from_dict({
        'name': 'cosio',
        'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
        'cell': {'length_a': cell[0], 'length_b': cell[1], 'length_c': cell[2]},
        'atom_sites': [
            {
                'id': site_id,
                'type_symbol': type_symbol,
                'wyckoff_letter': wyckoff,
                'fract': fract,
                'occupancy': occupancy,
                'adp_iso': adp_iso,
            }
            for site_id, type_symbol, wyckoff, fract, occupancy, adp_iso in sites
        ],
    })


def build_experiment(zero: float, scale: float, uvwxy: tuple) -> object:
    """The D20 experiment as project-file text, without a background."""
    u, v, w, lorentz_x, lorentz_y = uvwxy
    excluded = '\n'.join(
        f'{index} {start} {end}'
        for index, (start, end) in enumerate(FULLPROF_EXCLUDED_REGIONS, start=1)
    )
    text = f"""data_d20
_edi.schema_version 3
_experiment_type.beam_mode "constant wavelength"
_peak_profile.function cwl_tch_pseudo_voigt
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument_profile.broad_gauss_u {u}
_instrument_profile.broad_gauss_v {v}
_instrument_profile.broad_gauss_w {w}
_instrument_profile.broad_lorentz_x {lorentz_x}
_instrument_profile.broad_lorentz_y {lorentz_y}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.calib_twotheta_offset {zero}
loop_
_excluded_region.id
_excluded_region.start
_excluded_region.end
{excluded}
loop_
_linked_structure.structure_id
_linked_structure.scale
cosio {scale}
"""
    return ExperimentFactory.from_cif_str(text)


# %% [markdown]
# ## The fixed project
#
# FullProf's converged values with no background, against FullProf's calculated profile
# with its background removed.

# %%
project = Project()
project.structure = build_structure(TWIN_CELL, TWIN_ATOM_SITES)
project.experiment = build_experiment(TWIN_ZERO, TWIN_SCALE, TWIN_UVWXY)
verify.use_reference_grid(project.experiment, x)
project.analysis.calculate()

calc_ed_crysta = verify.restrict_to_included(
    project.experiment, project.experiment.data.intensity_calc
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
    tolerances=verify.AgreementTolerances(),
)
