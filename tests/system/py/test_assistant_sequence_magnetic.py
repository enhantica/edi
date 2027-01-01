"""Verify the final magnetic stage against the measured Co₂SiO₄ case."""

import json
import math
import shutil
from decimal import Decimal

import edi
import gemmi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
from tests.fixtures.assistant_sequence.oracles import CASES, FULLPROF, experiment_exclusions
from tests.system.py.test_assistant_fit_sequence import load_case
from tools.checks.cli_projects import form_factor_j0
from tools.testing.project_fixtures import fixture_project

COSIO = 'pd-neut-cwl_cosio-d20_2k'
LBCO = 'pd-neut-cwl_lbco-hrpt'
MOMENTS = {
    'Co1.crystalaxis_x',
    'Co1.crystalaxis_y',
    'Co2.crystalaxis_y',
}
CO1_MZ_PATH = 'structure.atom_site_moment[Co1].crystalaxis_z'
J2 = 'Co.j2_coefficient'
CO1_MZ = 'Co1.crystalaxis_z'


@pytest.mark.parametrize(
    ('case', 'phase'), [(COSIO, 'cosio'), (LBCO, 'lbco')], ids=['magnetic', 'nonmagnetic']
)
def test_a_run_whose_only_term_is_fixed_is_refused_without_a_fit(tmp_path, case, phase):
    project = load_case(tmp_path, case)
    scale = f'experiment.linked_structures[{phase}].scale'
    iterations = []
    report = project.fit_sequence(
        givens={'subset': [scale], 'fixed': [scale]},
        on_iteration=lambda record: iterations.append(record.iteration),
    )
    assert (report['status'], report['reason']) == ('refused', 'no_eligible_parameter'), (
        'The run says that there is nothing to fit'
    )
    assert not iterations and not any(row['tried'] for row in report['stages']), (
        'Nothing is fitted'
    )


@pytest.fixture(scope='module')
def cosio_reports(tmp_path_factory):
    root = tmp_path_factory.mktemp('cosio')
    dipole = load_case(root / 'dipole', COSIO).fit_sequence()
    destination = root / 'j0'
    shutil.copytree(CASES / COSIO / 'project', destination)
    form_factor_j0(destination)
    return {'dipole': dipole, 'j0': edi.Project.load(destination).fit_sequence()}


@pytest.fixture
def cosio_catalogue():
    return json.loads((CASES / COSIO / 'expected.json').read_text(encoding='utf-8'))


def marked_directions(block, prefix, category, *, identifier=None, collection=None):
    columns = block.get_mmcif_category(f'_{category}.')
    if identifier is None:
        return {
            f'{prefix}.{category}.{field}'
            for field, (value,) in columns.items()
            if isinstance(value, str) and value.endswith('()')
        }
    identities = columns.pop(identifier)
    return {
        f'{prefix}.{collection or category}[{identity}].{field}'
        for field, values in columns.items()
        for identity, value in zip(identities, values, strict=True)
        if isinstance(value, str) and value.endswith('()')
    }


def cosio_authored_directions(experiment, structure):
    # Co2 Biso and FCJ D/L are tied dependents. Their input values carry no free mark.
    return (
        marked_directions(experiment, 'experiment', 'instrument')
        | marked_directions(experiment, 'experiment', 'instrument_profile')
        | marked_directions(
            experiment,
            'experiment',
            'linked_structure',
            identifier='structure_id',
            collection='linked_structures',
        )
        | marked_directions(experiment, 'experiment', 'background', identifier='id')
        | marked_directions(structure, 'structure', 'cell')
        | marked_directions(
            structure,
            'structure',
            'atom_site',
            identifier='id',
            collection='atom_sites',
        )
        | marked_directions(structure, 'structure', 'atom_site_moment', identifier='label')
        | marked_directions(
            structure, 'structure', 'magnetic_form_factor', identifier='type_symbol'
        )
    )


def cosio_fullprof_residual_bound(experiment, mask):
    path = FULLPROF / COSIO / 'cosio_1.prf'
    lines = path.read_text(encoding='utf-8').splitlines()
    points = int(lines[1].split()[1])
    header = next(i for i, line in enumerate(lines) if 'Yobs' in line and 'Ycal' in line)
    profile = {
        Decimal(x): (Decimal(observed), Decimal(calculated))
        for x, observed, calculated, *_ in (
            line.split() for line in lines[header + 1 : header + 1 + points]
        )
    }
    assert len(profile) == points, 'The FullProf profile must cover each archived coordinate once'
    data = experiment.get_mmcif_category('_data.')
    selected = {
        Decimal(x): (Decimal(y), Decimal(sigma))
        for x, y, sigma in zip(
            data['two_theta'], data['intensity_meas'], data['intensity_meas_su'], strict=True
        )
        if Decimal(sigma) > 0 and not any(lo <= Decimal(x) <= hi for lo, hi in mask)
    }
    # The archive rounds observed and calculated counts to two decimal places.
    half_step = Decimal('0.005')
    assert all(
        x in profile and abs(observed - profile[x][0]) <= half_step
        for x, (observed, _) in selected.items()
    ), 'Every fitted measurement must match a FullProf profile row at its print precision'
    bound = math.fsum(
        float((abs(observed - profile[x][1]) + half_step) / sigma) ** 2
        for x, (observed, sigma) in selected.items()
    )
    return len(selected), bound


def test_cosio_dipole_sequence_matches_the_free_background_and_fullprof_objective_bound(
    cosio_reports,
):
    report = cosio_reports['dipole']
    project = CASES / COSIO / 'project'
    (experiment_path,) = (project / 'experiments').glob('*.edi')
    (structure_path,) = (project / 'structures').glob('*.edi')
    experiment = gemmi.cif.read_file(str(experiment_path)).sole_block()
    structure = gemmi.cif.read_file(str(structure_path)).sole_block()
    check_undetermined_cosio_mz(report)
    held = {row['path']: row['rule'] for row in report['held']}
    assert set(held.values()) <= {'undetermined'} and all('.broad_' in path for path in held), (
        'Only a width that the pattern does not tell may be held'
    )
    paths = cosio_authored_directions(experiment, structure) - held.keys()
    actual = [row['path'] for row in report['parameters']]
    assert report['status'] == 'completed' and (
        report['n_free'] == len(actual) == len(paths) and set(actual) == paths
    ), (
        'Each other authored direction must appear in the dipole result. '
        f'Missing {sorted(paths - set(actual))}, extra {sorted(set(actual) - paths)}'
    )
    (stage,) = [
        row for row in report['stages'] if row['name'] == 'first_fit' and row['status'] != 'undone'
    ]
    background = marked_directions(experiment, 'experiment', 'background', identifier='id')
    accepted = [path for path in stage['accepted'] if '.background[' in path]
    assert (
        stage['status'] == 'accepted'
        and set(accepted) == background
        and len(accepted) == len(background)
    ), 'The fit of all marked parameters must release each authored free intensity point once'

    mask = experiment_exclusions(experiment_path.read_text(encoding='utf-8').splitlines())
    points, bound = cosio_fullprof_residual_bound(experiment, mask)
    assert report['n_points'] == points, 'The fit and FullProf residuals must use the same mask'
    assert 0 < report['weighted_sum_of_squares'] <= bound, (
        'The dipole and free background must reach the FullProf j0 residual bound on the same rows'
    )
    assert report['reduced_chi_square'] == pytest.approx(
        report['weighted_sum_of_squares'] / (points - len(paths)), rel=1e-10, abs=1e-12
    ), 'The reported reduced objective must divide by the degrees of freedom of this fit'


def magnetic_values(report):
    return {
        row['name'].split('.', maxsplit=2)[2]: row['value']
        for row in report['parameters']
        if row['name'].split('.')[1] in {'atom_site_moment', 'magnetic_form_factor'}
    }


def test_cosio_dipole_sequence_fits_the_freed_moments_and_coefficient(cosio_reports):
    report = cosio_reports['dipole']
    assert report['status'] == 'completed', 'The run ends with a result'
    check_what_follows(report)
    check_undetermined_cosio_mz(report)
    assert magnetic_values(report).keys() == {*MOMENTS, CO1_MZ, J2}, (
        'The dipole fit must publish every freed moment component and the freed Co j2'
    )


def test_cosio_dipole_leaves_active_fixed_coefficient_and_other_moments_held(tmp_path):
    project = load_case(tmp_path, COSIO)
    for parameter in project.parameters:
        parameter.free = False
    factor = project.structure.magnetic_form_factor['Co'].j2_coefficient
    factor.value = 0.5
    freed = 'structure.atom_site_moment[Co1].crystalaxis_y'
    report = project.fit_sequence(givens={'subset': [freed]})
    assert report['status'] == 'completed' and magnetic_values(report).keys() == {
        'Co1.crystalaxis_y'
    }, 'Only the project-freed component may enter the dipole magnetic fit'
    assert not factor.free and factor.value == 0.5, (
        'An active dipole coefficient held by the project must stay fixed at its supplied value'
    )


def test_cosio_j0_sequence_matches_the_independent_fullprof_moments(
    cosio_reports, cosio_catalogue
):
    report = cosio_reports['j0']
    values = magnetic_values(report)
    limits = cosio_catalogue['variants']['form-factor-j0']['quantities']
    check_undetermined_cosio_mz(report)
    assert report['status'] == 'completed' and values.keys() == {*MOMENTS, CO1_MZ}, (
        'The j0 variant must publish the freed moments with its coefficient held'
    )
    values['rwp'] = report['rwp']
    for label, limit in limits.items():
        name = label.removeprefix('param.').removesuffix('.value')
        assert limit['kind'] == 'reference', (
            'Every j0 comparison must use an independent reference'
        )
        assert values[name] == pytest.approx(
            limit['value'], rel=limit['tol_rel'] or 0, abs=limit['tol_abs'] or 0
        ), f'{name} must agree with the FullProf j0 fit within the catalogue tolerance'


def archived_cosio_moments():
    archive = FULLPROF / COSIO / 'cosio.out'
    final = archive.read_text(encoding='utf-8').rsplit(
        'Magnetic Moment Components and Standard Deviations', 1
    )[-1]
    return tuple(
        next(line for line in final.splitlines() if line.startswith(f' {site} ')).split()
        for site in ('Co1_1', 'Co2_1')
    )


def check_undetermined_cosio_mz(report):
    co1, _ = archived_cosio_moments()
    value, su = map(float, co1[5:7])
    assert su > 0 and abs(value) < 2 * su, (
        'The independent D20 FullProf moment table must place Co1 Mz below two s.u.'
    )
    assert report['undetermined'] == [CO1_MZ_PATH], (
        'The report names the independently undetermined Co1 Mz, and no other term'
    )
    (fitted,) = [row for row in report['parameters'] if row['path'] == CO1_MZ_PATH]
    assert abs(fitted['value']) < 2 * fitted['su'], 'It stays fitted, within two s.u. of zero'


def test_cosio_j0_sequence_matches_archived_fullprof_moment_uncertainties(cosio_reports):
    co1, co2 = archived_cosio_moments()
    values = magnetic_values(cosio_reports['j0'])
    domain = math.copysign(1, values['Co1.crystalaxis_y'])
    for actual, value, sigma in (
        (domain * values['Co1.crystalaxis_x'], co1[1], co1[2]),
        (domain * values['Co1.crystalaxis_y'], co1[3], co1[4]),
        (abs(values['Co2.crystalaxis_y']), co2[3], co2[4]),
    ):
        assert actual == pytest.approx(float(value), abs=2 * float(sigma)), (
            'The j0-only fit matches the final FullProf moments within two s.u.'
        )


CEB6 = 'pd-neut-cwl_ceb6-d20'


def test_single_magnetic_group_keeps_normal_scale_fit(tmp_path):
    project = load_case(tmp_path, COSIO)
    scale = 'experiment.linked_structures[cosio].scale'
    report = project.fit_sequence(givens={'subset': [scale]})
    (stage,) = [
        row for row in report['stages'] if row['name'] == 'first_fit' and row['status'] != 'undone'
    ]
    assert stage['status'] == 'accepted' and stage['accepted'] == [scale], (
        'A single phase supplying nuclear and magnetic intensity fits its scale normally'
    )


CEB6_SCALE = 'experiment.linked_structures[ceb6_55_360].scale'
CEB6_MODES = [f'structures[ceb6_55_360].iso_magneticmode[{index}].value' for index in (1, 2)]


def ceb6_sequence(tmp_path, subset):
    project = load_case(tmp_path, CEB6)
    scale = project.experiments[0].linked_structures['ceb6_55_360'].scale
    original, scale.free = scale.value, True
    return original, project.fit_sequence(givens={'subset': subset}), scale


def test_difference_pattern_holds_scale_and_explains_why(tmp_path):
    original, report, scale = ceb6_sequence(tmp_path, [CEB6_SCALE, *CEB6_MODES])
    assert scale.value == original and all(
        CEB6_SCALE not in row['tried'] for row in report['stages']
    ), 'With no nuclear contributor, a scale beside fitted moments stays at the supplied value'
    assert {row['path'] for row in report['parameters']} == set(CEB6_MODES), (
        'The moments are fitted in place of the scale'
    )
    (held,) = [row for row in report['held'] if row['path'] == CEB6_SCALE]
    reason = f'{held["rule"]} {report["table"]}'.lower().replace('_', ' ')
    assert 'difference' in reason or 'nuclear' in reason, (
        'The named hold identifies the difference data or its missing nuclear contributor'
    )


def test_difference_pattern_fits_a_ticked_scale_beside_held_moments(tmp_path):
    # ADR-0124: the held moments tell the scale.
    original, report, scale = ceb6_sequence(tmp_path, [CEB6_SCALE])
    assert report['status'] == 'completed' and not report['held'], 'Nothing holds the scale'
    assert [row['path'] for row in report['parameters']] == [CEB6_SCALE], (
        'The ticked scale is the one fitted parameter of the difference pattern'
    )
    # A magnetic intensity is the scale times the square of the moment. FullProf fitted the two
    # mode amplitudes at the original scale, and the example holds both at 0.56569. One scale
    # cannot follow two unequal amplitudes, so it meets their mean square only within 15 %.
    quantities = json.loads((fixture_project(CEB6).parent / 'expected.json').read_text())[
        'quantities'
    ]
    amplitudes = [
        quantities[f'param.ceb6_55_360.iso_magneticmode.{index}.value.value'] for index in (1, 2)
    ]
    assert all(row['kind'] == 'reference' for row in amplitudes), 'Both are the FullProf values'
    square = sum(row['value'] ** 2 for row in amplitudes) / 2
    assert scale.value == pytest.approx(original * square / 0.56569**2, rel=0.15), (
        'The scale beside held moments agrees with the moments FullProf found at a held scale'
    )
