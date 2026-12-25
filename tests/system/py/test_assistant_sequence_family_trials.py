"""Use one measured, identifiable direction to witness each family stage in isolation."""

import pytest

from tests.system.py.test_assistant_fit_sequence import archived_path, load_case

# These are parameter identities from the shipped measurement starts. Each group is
# chosen independently of the sequence planner so a mistaken skip cannot satisfy it.
# Isolating groups also lets a valid late stage run even when the all-parameter
# sequence legitimately hands back at an earlier stage.
TRIALS = {
    'pd-neut-tof_si-sepd': {
        'scale': 'sepd.linked_structure.si.scale',
        'background': 'sepd.background.1.intensity',
        'calibration': 'sepd.instrument.calib_d_to_tof_linear',
        'profile': 'sepd.instrument_profile.broad_gauss_sigma_1',
        'asymmetry': 'sepd.instrument_profile.decay_beta_0',
        'adp': 'si.atom_site.Si.adp_iso',
    },
    'pd-xray-cwl_pbso4-lab': {
        'scale': 'lab.linked_structure.pbso4.scale',
        'background': 'lab.background.1.coef',
        'profile': 'lab.instrument_profile.broad_gauss_w',
        'asymmetry': 'lab.instrument_profile.asym_bb_a0',
        'wavelength_ratio': 'lab.instrument.setup_wavelength_2_to_1_ratio',
        'adp': 'pbso4.atom_site.Pb.adp_iso',
        'coordinates': 'pbso4.atom_site.Pb.fract_x',
    },
    'pd-neut-xray-cwl_pbso4-d1a-lab': {
        'scale': 'd1a.linked_structure.pbso4.scale',
        'background': ('d1a.background.1.intensity', 'lab.background.1.coef'),
        'profile': (
            'd1a.instrument_profile.broad_gauss_w',
            'lab.instrument_profile.broad_gauss_w',
        ),
        'asymmetry': ('d1a.instrument_profile.asym_bb_a0', 'lab.instrument_profile.asym_bb_a0'),
        'wavelength_ratio': 'lab.instrument.setup_wavelength_2_to_1_ratio',
        'adp': 'pbso4.atom_site.Pb.adp_iso',
        'coordinates': 'pbso4.atom_site.Pb.fract_x',
    },
    'pd-neut-tof_ferrite-austenite-beer_joint': {
        'scale': 'expt_n2.linked_structure.ferrite.scale',
        'background': ('expt_n2.background.1.intensity', 'expt_s2.background.1.intensity'),
        'calibration': (
            'expt_n2.instrument.calib_d_to_tof_linear',
            'expt_s2.instrument.calib_d_to_tof_linear',
        ),
        'profile': (
            'expt_n2.instrument_profile.broad_gauss_sigma_1',
            'expt_s2.instrument_profile.broad_gauss_sigma_1',
        ),
        'adp': 'ferrite.atom_site.Fe.adp_iso',
    },
    'sc-neut-cwl_pr2nio4-5c2': {
        'scale': 'llb_5c2.linked_structure.pr2nio4.scale',
        'coordinates': 'pr2nio4.atom_site.Pr.fract_z',
        'adp': 'pr2nio4.atom_site.Od.adp_iso',
    },
    'sc-neut-tof_taurine-senju': {
        'scale': 'senju_1.linked_structure.taurine.scale',
        'extinction': 'senju_1.extinction.coefficient_11',
        'coordinates': 'taurine.atom_site.S1.fract_x',
        'adp': 'taurine.atom_site_aniso.S1.adp_11',
    },
}
ANCHORED = {'calibration', 'wavelength_ratio', 'absorption'}
PER_BANK = {'background', 'profile', 'asymmetry', 'asymmetry_release', *ANCHORED}
JOINT_POWDER = {'pd-neut-xray-cwl_pbso4-d1a-lab', 'pd-neut-tof_ferrite-austenite-beer_joint'}
BEER = 'pd-neut-tof_ferrite-austenite-beer_joint'
BEER_ORDER = [
    ('scale', ''),
    *[
        (group, bank)
        for group in (
            'background',
            'calibration',
            'profile',
            'asymmetry',
            'asymmetry_release',
            'wavelength_ratio',
            'absorption',
        )
        for bank in ('expt_n2', 'expt_s2')
    ],
    ('adp', ''),
    ('coordinates', ''),
]


def lacks_direction(row):
    """A stage with nothing to try; no tied apertures, no tie to release (ADR-0124)."""
    reason = 'no_tie' if row['name'] == 'asymmetry_release' else 'no_eligible_parameter'
    return row['status'] == 'skipped' and row['reason'] == reason and row['tried'] == []


def direction(project, name):
    if '.atom_site_aniso.' in name:
        _, _, site, field = name.split('.')
        return f'structure.atom_site_aniso[{site}].{field}'
    return archived_path(project, name)


@pytest.mark.parametrize(
    ('case', 'stage', 'name'),
    [
        pytest.param(case, stage, name, id=f'{case}-{stage}-{name.split(".")[0]}')
        for case, stages in TRIALS.items()
        for stage, names in stages.items()
        for name in ((names,) if isinstance(names, str) else names)
    ],
)
def test_each_eligible_group_reaches_a_measured_native_trial(tmp_path, case, stage, name):
    project = load_case(tmp_path, case)
    path = direction(project, name)
    scope = name.split('.')[0] if case in JOINT_POWDER and stage in PER_BANK else ''
    anchor = f'{scope}.{stage}' if scope else stage
    visits = []
    # A full BEER settlement includes a second expensive calculation. Stop the
    # isolated measured control at its first live iteration and check the exact
    # set of preceding stage skips and the stage it was in. The full sequence has
    # a separate science gate.
    report = project.fit_sequence(
        givens={'subset': [path], 'anchors': [anchor] if stage in ANCHORED else []},
        on_iteration=lambda record: visits.append(record.iteration),
        should_cancel=lambda: case == BEER and bool(visits),
    )
    if case == BEER:
        assert visits == [1] and report['status'] == 'cancelled', (
            'The selected BEER direction must reach its first real native iteration'
        )
        reached = BEER_ORDER[: BEER_ORDER.index((stage, scope)) + 1]
        assert [(row['name'], row['scope']) for row in report['stages']] == reached, (
            'The first BEER trial must be reached at its declared group and bank'
        )
        *preceding, running = report['stages']
        assert all(lacks_direction(row) for row in preceding), (
            'Every preceding BEER group must skip the direction reserved for the selected group'
        )
        assert (running['status'], running['reason'], running['tried']) == (
            'cancelled',
            'cancelled',
            [path],
        ), 'The report ends with the stopped stage, which tried only the selected direction'
        return
    tried = [row for row in report['stages'] if row['tried']]
    assert [(row['name'], row['scope'], row['tried']) for row in tried] == [
        (stage, scope, [path])
    ], 'Only the independently selected direction may reach the documented family stage and bank'
    # An asymmetry stage the fit cannot settle (no covariance, or a worse fit) is undone
    # and the sequence goes on.
    undone = (
        stage == 'asymmetry'
        and tried[0]['status'] == 'rejected'
        and tried[0]['reason'] in {'missing_covariance', 'objective_rose'}
    )
    assert visits and (tried[0]['status'] in {'accepted', 'handed_back'} or undone), (
        'The eligible direction must reach a real engine iteration before a stage can settle'
    )
    assert all(lacks_direction(row) for row in report['stages'] if not row['tried']), (
        'Every other stage in the isolated subset lacks an eligible direction'
    )


@pytest.mark.parametrize(
    ('case', 'stage', 'name', 'reason'),
    [
        (
            'pd-neut-tof_si-sepd',
            'calibration',
            TRIALS['pd-neut-tof_si-sepd']['calibration'],
            'no_anchor',
        ),
        (
            'pd-xray-cwl_pbso4-lab',
            'wavelength_ratio',
            TRIALS['pd-xray-cwl_pbso4-lab']['wavelength_ratio'],
            'no_anchor',
        ),
        ('pd-neut-tof_si-sepd', 'coordinates', 'si.atom_site.Si.fract_x', 'no_eligible_parameter'),
        (
            'pd-neut-tof_ferrite-austenite-beer_joint',
            'coordinates',
            'ferrite.atom_site.Fe.fract_x',
            'no_eligible_parameter',
        ),
    ],
    ids=['unanchored-sepd', 'unanchored-ka-doublet', 'silicon-special-site', 'iron-special-site'],
)
def test_no_native_trial_for_unanchored_or_symmetry_fixed_terms(
    tmp_path, case, stage, name, reason
):
    project = load_case(tmp_path, case)
    visits = []
    report = project.fit_sequence(
        givens={'subset': [direction(project, name)]},
        on_iteration=lambda record: visits.append(record.iteration),
    )
    (outcome,) = [row for row in report['stages'] if row['name'] == stage]
    assert not visits and not outcome['tried'], 'The given direction must never call the fitter'
    assert (outcome['status'], outcome['reason']) == ('skipped', reason), (
        'The skip must identify the actual missing anchor or the symmetry-fixed coordinate'
    )


@pytest.mark.parametrize(
    ('case', 'stage'),
    [
        ('pd-xray-cwl_pbso4-lab', 'absorption'),
        ('pd-neut-tof_ferrite-austenite-beer_joint', 'asymmetry'),
        ('sc-neut-cwl_pr2nio4-5c2', 'extinction'),
    ],
    ids=['no-absorption-model', 'symmetric-beer-peak', 'no-5c2-extinction'],
)
def test_absent_parameter_groups_have_a_model_specific_stage_skip(tmp_path, case, stage):
    project = load_case(tmp_path, case)
    if stage == 'absorption':
        assert project.experiments[0].absorption.type == 'none', (
            'The X-ray witness must have no active absorption model'
        )
    elif stage == 'asymmetry':
        assert all(
            exp.peak_profile.function.name == 'TOF_PSEUDO_VOIGT' for exp in project.experiments
        ), 'Both BEER banks must use the symmetric TOF profile'
    else:
        assert project.experiments[0].extinction.type == 'none', (
            'The CW reflection witness must have no active extinction model'
        )
    # Hold a known direction so this preflight can report model-specific skip
    # reasons even when the full fit would hand back before the absent group.
    scale = direction(project, TRIALS[case]['scale'])
    report = project.fit_sequence(givens={'subset': [scale], 'fixed': [scale]})
    stages = [row for row in report['stages'] if row['name'] == stage]
    assert len(stages) == (2 if case in JOINT_POWDER else 1), (
        'The report must visit each relevant absent group, including each BEER bank'
    )
    assert all(
        row['status'] == 'skipped'
        and row['reason'] == 'no_eligible_parameter'
        and not row['tried']
        for row in stages
    ), 'A physically absent group must record no eligible parameter'
