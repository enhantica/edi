"""Exercise the standard fit through the public Python project entry point."""

import json
import math
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import (
    CASES,
    FAMILIES,
    FULLPROF,
    POWDER_PROFILES,
    ROOT,
    beer_banks,
    excluded_regions,
    pbso4_asymmetry_off_banks,
    powder_rows,
    reduced_interval,
    reflection_rows,
    selected_beer_observations,
)
from tools.checks.cli_projects import fix_asymmetry_off


def load_case(tmp_path, case):
    start = CASES / case / 'project'
    destination = tmp_path / 'project'
    shutil.copytree(start, destination)
    return edi.Project.load(destination)


def archived_path(project, name):
    """Translate FullProf's mapped .edi name into the sequence argument grammar."""
    block, category, *parts = name.split('.')
    experiment_names = {experiment.name for experiment in project.experiments}
    if block in experiment_names:
        prefix = f'experiments[{block}]' if len(experiment_names) > 1 else 'experiment'
    else:
        prefix = f'structures[{block}]' if len(project.structures) > 1 else 'structure'
    if category in {'atom_site', 'linked_structure', 'background'}:
        plural = {'atom_site': 'atom_sites', 'linked_structure': 'linked_structures'}
        return f'{prefix}.{plural.get(category, category)}[{parts[0]}].{parts[1]}'
    return f'{prefix}.{category}.{parts[0]}'


def snapshot(project):
    return [(parameter.value, parameter.free) for parameter in project.parameters]


def require_entry_point():
    assert callable(getattr(edi.Project, 'fit_sequence', None)), (
        'The public Python Project must expose the same standard fit sequence as the assistant'
    )


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_sequence_reports_stages_and_the_accepted_fit(tmp_path, case):
    require_entry_point()
    project = load_case(tmp_path, case)
    report = project.fit_sequence()
    stages = report['stages']
    assert stages, 'The report must record the stages the engine considered'
    order = [stage['name'] for stage in stages]
    assert report['status'] == 'completed', (
        f'{case} must exercise its planned ending, received {report["reason"]}'
    )
    assert set(FAMILIES[case]) <= set(order), 'The sequence must visit all declared groups'
    first = [order.index(group) for group in FAMILIES[case]]
    assert first == sorted(first), 'The sequence must use the experiment family release order'
    if case.startswith('sc-'):
        assert set(order) <= set(FAMILIES[case]), (
            'Single crystal must keep cell, powder profile and background out of the sequence'
        )
    assert all(stage['status'] != 'skipped' or stage['reason'] for stage in stages), (
        'Every skipped group must carry its reason'
    )
    summary = report
    assert summary['reason'] in {'plateau', 'pass_limit'}, (
        'The standard comparison start must complete with one of the bounded stop reasons'
    )
    assert summary['n_points'] > summary['n_free'] > 0, 'The finished fit must have valid N and P'
    assert summary['degrees_of_freedom'] == summary['n_points'] - summary['n_free'], (
        'Reduced chi square must use included observations minus independent variables'
    )
    assert math.isfinite(summary['reduced_chi_square']), (
        'The native result must report a finite accepted reduced objective'
    )
    parameters = report['parameters']
    assert len({row['path'] for row in parameters}) == len(parameters) == summary['n_free'], (
        'The report must identify each independent free parameter exactly once'
    )
    assert all(math.isfinite(row['value']) for row in parameters), (
        'All accepted free values must be finite'
    )
    assert all(row['su'] is not None or row['su_reason'] for row in parameters), (
        'Every free parameter must have a standard uncertainty or its absence explained'
    )
    assert f'Rwp {100 * report["rwp"]:.2f} %' in report['table'], (
        'The report table must display the fractional Rwp as a nonzero percent'
    )


def test_invalid_scope_leaves_the_project_untouched(tmp_path):
    require_entry_point()
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    before = snapshot(project)
    report = project.fit_sequence(scope={'experiments': ['nope']})
    assert report['reason'].split(':')[0] == 'invalid_scope', (
        'An unknown experiment must be rejected before the first stage'
    )
    assert not report['stages'] and snapshot(project) == before, (
        'An invalid scope must leave the starting free population untouched'
    )


SCIENCE_CASES = (
    'pd-neut-cwl_lbco-hrpt',
    'pd-xray-cwl_pbso4-lab',
    'sc-neut-cwl_pr2nio4-5c2',
    'sc-neut-tof_taurine-senju',
)


@pytest.mark.parametrize('case', SCIENCE_CASES)
def test_sequence_reaches_matched_fullprof_values(tmp_path, case):
    require_entry_point()
    project = load_case(tmp_path, case)
    reference = json.loads((FULLPROF / case / 'reference.json').read_text(encoding='utf-8'))
    quantities = json.loads((CASES / case / 'expected.json').read_text(encoding='utf-8'))[
        'quantities'
    ]
    n_free = int(quantities['n_free']['value'])
    # Powder parameter codes name the fit directions. The reflection cases carry them in the
    # delivered project's free set, recorded in their FullProf provenance.
    names = reference.get('parameter_codes')
    subset = [archived_path(project, name) for name in names] if names else None
    report = project.fit_sequence(givens={'subset': subset} if subset else None)
    assert report['n_free'] == n_free, (
        'The staged fit must use the FullProf independent free count'
    )
    check_reference_values(report, quantities, names, case)

    if case == 'sc-neut-tof_taurine-senju':
        points, lower, upper = 947, 24676 / 812, 24676 / 812
        archived_su = reference['fullprof_parameters']['1']['uncertainty']
        scales = [
            row
            for row in report['parameters']
            if row['name'] == 'senju_1.linked_structure.taurine.scale'
        ]
        assert len(scales) == 1, 'The report must identify the first SENJU scale parameter'
        assert round(scales[0]['su'], 2) == round(archived_su / 0.20, 2), (
            'The first scale uncertainty must undo the FullProf codeword factor of 0.20'
        )
        assert scales[0]['unit'] in {'', '1'}, 'Dataset scale is dimensionless'
    else:
        rows = (
            powder_rows(case, POWDER_PROFILES[case])
            if case in POWDER_PROFILES
            else reflection_rows(case)
        )
        points, lower, upper = reduced_interval(rows, n_free)
    assert report['n_points'] == points, 'The sequence must fit the same observations as FullProf'
    assert lower * 0.99 <= report['reduced_chi_square'] <= upper * 1.01, (
        'Reduced chi square must match the independent FullProf residuals within the science limit'
    )


def check_reference_values(report, quantities, names, case):
    parameters = {row['name']: row['value'] for row in report['parameters']}
    if names:
        assert parameters.keys() == names.keys(), (
            'The staged fit must retain every independently matched direction'
        )
    for label, limit in quantities.items():
        if limit['kind'] != 'reference' or label == 'n_free':
            continue
        if label == 'rwp':
            actual = report['rwp']
        elif label.startswith('param.') and label.endswith('.value'):
            suffix = label.removeprefix('param.').removesuffix('.value')
            suffix = suffix.replace('cell_length_', 'cell.length_')
            matches = [
                value
                for path, value in parameters.items()
                if path == suffix or path.endswith('.' + suffix)
            ]
            assert len(matches) == 1, 'A fitted FullProf value must resolve to one report identity'
            actual = matches[0]
        else:
            continue
        assert actual == pytest.approx(
            limit['value'], rel=limit['tol_rel'] or 0, abs=limit['tol_abs'] or 0
        ), f'{case} must reach its independent FullProf limit for {label}'


def match_beer_observations(tmp_path, case):
    start = CASES / case / 'project'
    destination = tmp_path / 'project'
    shutil.copytree(start, destination)
    experiment = destination / 'experiments/expt_n2.edi'
    text = experiment.read_text(encoding='utf-8')
    # The published project supplies sigma=1 here; the original observation has no usable sigma.
    experiment.write_text(
        text.replace('2 130000.00 180000.00\n', '2 130000.00 180000.00\n3 40221.938 40221.940\n'),
        encoding='utf-8',
    )
    project = edi.Project.load(destination)
    raw = ROOT / 'tests/fixtures/multiphase/beer/data'
    for bank in ('s2', 'n2'):
        name = f'expt_{bank}'
        regions = excluded_regions(case, f'{name}.edi')
        selected = selected_beer_observations(
            raw / f'Duplex_in_HR_for_IRF_{bank.upper()}.dat', regions
        )
        expected = {float(coordinate) for coordinate, _, _ in selected.values()}
        data = project.experiments[name].data
        masks = [(float(lo), float(hi)) for lo, hi in regions]
        if bank == 'n2':
            masks.append((40221.938, 40221.940))
        admitted = {
            float(x)
            for x, sigma in zip(data.time_of_flight, data.intensity_meas_su, strict=True)
            if sigma > 0 and not any(lo <= x <= hi for lo, hi in masks)
        }
        assert admitted == expected, (
            f'{name} must fit the exact FullProf observation coordinates after exclusions'
        )
    return project


def test_joint_beer_sequence_preserves_fullprof_values_and_uses_weights_as_written(tmp_path):
    require_entry_point()
    case = 'pd-neut-tof_ferrite-austenite-beer_joint'
    project = match_beer_observations(tmp_path, case)
    reference = json.loads(
        (ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json').read_text(encoding='utf-8')
    )
    keys = set(reference['parameters'])
    tied_pair = {'ferrite.atom_site.Fe.adp_iso', 'austenite.atom_site.Fe.adp_iso'}
    assert tied_pair <= keys, 'The independent BEER parameter table must include both tied sites'
    report = project.fit_sequence(
        givens={
            'subset': sorted(archived_path(project, key) for key in keys),
            'anchors': ['calibration'],
        }
    )
    summary = report
    assert summary['n_free'] == reference['n_free'], (
        'The joint reference counts the two related Biso values as one fitted direction'
    )
    values = {row['name']: row['value'] for row in report['parameters']}
    assert keys - tied_pair <= values.keys() and len(tied_pair & values.keys()) == 1, (
        'BEER must preserve its 75 independent fit directions and the shared displacement'
    )
    for key, actual in values.items():
        expected, su = reference['parameters'][key]
        assert actual == pytest.approx(expected, abs=su, rel=0), (
            f'BEER {key} must agree with the FullProf value within its standard uncertainty'
        )

    banks = {row['name']: row for row in summary['banks']}
    for bank, rwp in reference['rwp'].items():
        assert banks[bank]['rwp'] == pytest.approx(rwp, rel=0.05, abs=0), (
            'Each BEER bank must reach its own independent FullProf Rwp'
        )
    points, low, high = reduced_interval(beer_banks(), reference['n_free'])
    assert summary['n_points'] == points, (
        'The weighted objective must cover the matched FullProf points'
    )
    assert low * 0.99 <= summary['reduced_chi_square'] <= high * 1.01, (
        'The BEER comparison must pool the independent residuals using weights as written'
    )


def test_held_cell_stays_fixed_and_reuses_the_mixed_site_relation(tmp_path):
    require_entry_point()
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    structure = project.structures['lbco']
    cell = structure.cell.length_a
    start = cell.value
    ties_before = len(project.analysis.constraints)
    report = project.fit_sequence(
        scope={'experiments': ['hrpt']}, givens={'fixed': ['structure.cell.length_a']}
    )
    assert cell.value == start and not any(
        row['path'].endswith('.cell.length_a') for row in report['parameters']
    ), 'A fixed cell given must remain unchanged and outside every accepted fitted set'
    assert len(project.analysis.constraints) == ties_before == 1, (
        'The standard fit must reuse the mixed-site displacement relation already in the project'
    )
    sites = {site.id: site for site in structure.atom_sites}
    assert sites['La'].adp_iso.value == sites['Ba'].adp_iso.value, (
        'The mixed-site displacement relation must remain active after the fit'
    )


def test_joint_powder_matches_fullprof_for_the_shared_factors(tmp_path):
    require_entry_point()
    case = 'pd-neut-xray-cwl_pbso4-d1a-lab'
    project = load_case(tmp_path, case)
    reference = json.loads((FULLPROF / case / 'reference.json').read_text(encoding='utf-8'))
    report = project.fit_sequence(
        givens={'subset': [archived_path(project, key) for key in reference['parameter_codes']]}
    )
    summary = report
    assert summary['n_free'] == reference['n_free'], (
        'The mixed neutron and X-ray case must preserve its FullProf free population'
    )
    assert summary['rwp'] == pytest.approx(reference['r_wp'], rel=0.05, abs=0), (
        'The mixed neutron and X-ray fit must reach its independent pooled Rwp limit'
    )
    assert {row['name'] for row in summary['banks']} == {'d1a', 'lab'}, (
        'The joint report must retain the individual neutron and X-ray rows'
    )


def test_stage_population_survives_each_later_release(tmp_path):
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    report = project.fit_sequence()
    actual = {row['name'] for row in report['stages'] if row['status'] in {'accepted', 'reduced'}}
    assert actual == {'scale', 'background', 'profile', 'adp'}, (
        'The LBCO fixture must exercise each of its eligible groups'
    )
    accepted = {path for row in report['stages'] for path in row['accepted']}
    published = {row['path'] for row in report['parameters']}
    assert accepted == published, 'Every accepted direction must reach the final population'
    assert all(row['stopping_rule'] for row in report['stages'] if row['accepted']), (
        'Every accepted native fit must record its own stopping rule'
    )


def test_joint_powder_asymmetry_off_matches_mapped_fullprof_values(tmp_path):
    case = 'pd-neut-xray-cwl_pbso4-d1a-lab'
    home = tmp_path / 'project'
    shutil.copytree(CASES / case / 'project', home)
    fix_asymmetry_off(home)
    project = edi.Project.load(home)
    archive = FULLPROF / case / 'asymmetry-off'
    reference = json.loads((archive / 'reference.json').read_text(encoding='utf-8'))
    mapping = reference['parameter_codes']
    report = project.fit_sequence(
        givens={'subset': [archived_path(project, name) for name in mapping]}
    )
    actual = {row['name']: row for row in report['parameters']}
    assert actual.keys() == mapping.keys() and report['n_free'] == reference['n_free'], (
        'The asymmetry-off fit must reproduce the archived independent directions'
    )
    for name, code in mapping.items():
        expected = reference['fullprof_parameters'][str(code)]
        assert actual[name]['value'] == pytest.approx(
            expected['value'], rel=0, abs=max(5e-9, expected['uncertainty'])
        ), f'{name} must agree with the archived asymmetry-off parameter and uncertainty'
    assert report['rwp'] == pytest.approx(reference['r_wp'], rel=0.05, abs=0), (
        'The asymmetry-off pooled Rwp must match the independent FullProf result'
    )
    banks = {row['name']: row['rwp'] for row in report['banks']}
    assert banks == pytest.approx(reference['r_wp_by_bank'], rel=0.05, abs=0), (
        'Both asymmetry-off bank factors must match their independent FullProf results'
    )

    profiles = pbso4_asymmetry_off_banks(home / 'analysis/analysis.edi')
    points, low, high = reduced_interval(profiles, reference['n_free'])
    assert report['n_points'] == points, (
        'The asymmetry-off fit must use the selected FullProf observation population'
    )
    assert low * 0.99 <= report['reduced_chi_square'] <= high * 1.01, (
        'The asymmetry-off objective must reach the independently replayed profile result'
    )
