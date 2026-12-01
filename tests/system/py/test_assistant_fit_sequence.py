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
    powder_rows,
    reduced_interval,
    reflection_rows,
)
from tests.fixtures.multiphase.support import stage_delivered_corpus_project


def load_case(tmp_path, case):
    start = CASES / case / 'project'
    destination = tmp_path / 'project'
    if case == 'pd-neut-tof_ferrite-austenite-beer_joint':
        stage_delivered_corpus_project(start, 'beer-ferrite-austenite', destination)
    else:
        shutil.copytree(start, destination)
    return edi.Project.load(destination)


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
    order = [stage['group'] for stage in stages]
    first = [order.index(group) for group in FAMILIES[case]]
    assert first == sorted(first), 'The sequence must use the experiment family release order'
    if case.startswith('sc-'):
        assert set(order) <= set(FAMILIES[case]), (
            'Single crystal must keep cell, powder profile and background out of the sequence'
        )
    assert all(stage['status'] != 'skipped' or stage['reason'] for stage in stages), (
        'Every skipped group must carry its reason'
    )
    summary = report['summary']
    assert summary['stop_reason'] in {'plateau', 'pass_limit'}, (
        'The standard comparison start must complete with one of the bounded stop reasons'
    )
    assert summary['n'] > summary['p'] > 0, 'The finished fit must have valid N and P'
    assert summary['dof'] == summary['n'] - summary['p'], (
        'Reduced chi square must use included observations minus independent variables'
    )
    assert summary['reduced_chi_square'] == pytest.approx(summary['wss'] / summary['dof']), (
        'The native result must report the accepted weighted objective using N minus P'
    )
    parameters = report['parameters']
    assert len({row['path'] for row in parameters}) == len(parameters) == summary['p'], (
        'The report must identify each independent free parameter exactly once'
    )
    assert all(math.isfinite(row['final']) for row in parameters), (
        'All accepted free values must be finite'
    )
    assert all(row['su'] is not None or row['su_reason'] for row in parameters), (
        'Every free parameter must have a standard uncertainty or its absence explained'
    )
    assert report.table().strip(), 'The shared report must provide a result table'


def test_invalid_scope_leaves_the_project_untouched(tmp_path):
    require_entry_point()
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    before = tuple(project.free_parameters)
    report = project.fit_sequence(scope={'experiments': ['nope']})
    assert report['summary']['reason'] == 'invalid_scope', (
        'An unknown experiment must be rejected before the first stage'
    )
    assert not report['stages'] and tuple(project.free_parameters) == before, (
        'An invalid scope must leave the starting free population untouched'
    )


SCIENCE_CASES = (*POWDER_PROFILES, 'sc-neut-cwl_pr2nio4-5c2', 'sc-neut-tof_taurine-senju')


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
    keys = sorted(reference.get('parameter_codes') or reference['report_values'])
    report = project.fit_sequence(givens={'subset': keys})
    summary = report['summary']
    assert summary['p'] == n_free, 'The staged fit must use the FullProf independent free count'
    parameters = {row['path']: row['final'] for row in report['parameters']}
    assert all(
        sum(path == key or path.endswith('.' + key) for path in parameters) == 1 for key in keys
    ), 'The staged fit must retain every independently matched direction'
    for label, limit in quantities.items():
        if limit['kind'] != 'reference' or label == 'n_free':
            continue
        if label == 'rwp':
            actual = summary['wr_f_squared' if case.startswith('sc-') else 'rwp']
        elif label.startswith('param.') and label.endswith('.value'):
            suffix = label.removeprefix('param.').removesuffix('.value')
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

    if case == 'sc-neut-tof_taurine-senju':
        points, lower, upper = 947, 24676 / 812, 24676 / 812
    else:
        rows = (
            powder_rows(case, POWDER_PROFILES[case])
            if case in POWDER_PROFILES
            else reflection_rows(case)
        )
        points, lower, upper = reduced_interval(rows, n_free)
    assert summary['n'] == points, 'The sequence must fit the same observations as FullProf'
    assert lower * 0.99 <= summary['reduced_chi_square'] <= upper * 1.01, (
        'Reduced chi square must match the independent FullProf residuals within the science limit'
    )


def test_joint_beer_sequence_preserves_fullprof_values_and_uses_weights_as_written(tmp_path):
    require_entry_point()
    case = 'pd-neut-tof_ferrite-austenite-beer_joint'
    project = load_case(tmp_path, case)
    reference = json.loads(
        (ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json').read_text(encoding='utf-8')
    )
    keys = set(reference['parameters'])
    tied_pair = {'ferrite.atom_site.Fe.adp_iso', 'austenite.atom_site.Fe.adp_iso'}
    assert tied_pair <= keys, 'The independent BEER parameter table must include both tied sites'
    report = project.fit_sequence(givens={'subset': sorted(keys), 'anchors': ['s2', 'n2']})
    summary = report['summary']
    assert summary['p'] == reference['n_free'], (
        'The joint reference counts the two related Biso values as one fitted direction'
    )
    values = {row['path']: row['final'] for row in report['parameters']}
    assert keys - tied_pair <= values.keys() and len(tied_pair & values.keys()) == 1, (
        'BEER must preserve its 75 independent fit directions and the shared displacement'
    )
    for key, actual in values.items():
        expected, su = reference['parameters'][key]
        assert actual == pytest.approx(expected, abs=su, rel=0), (
            f'BEER {key} must agree with the FullProf value within its standard uncertainty'
        )

    for bank, rwp in reference['rwp'].items():
        assert summary['datasets'][bank]['rwp'] == pytest.approx(rwp, rel=0.05, abs=0), (
            'Each BEER bank must reach its own independent FullProf Rwp'
        )
    points, low, high = reduced_interval(beer_banks(), reference['n_free'])
    assert summary['n'] == points, 'The weighted objective must cover the matched FullProf points'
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
        scope={'experiments': ['hrpt']}, givens={'fixed': ['lbco.cell.length_a']}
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
    report = project.fit_sequence(givens={'subset': sorted(reference['parameter_codes'])})
    summary = report['summary']
    assert summary['p'] == reference['n_free'], (
        'The mixed neutron and X-ray case must preserve its FullProf free population'
    )
    assert summary['rwp'] == pytest.approx(reference['r_wp'], rel=0.05, abs=0), (
        'The mixed neutron and X-ray fit must reach its independent pooled Rwp limit'
    )
    assert set(summary['datasets']) == {'d1a', 'lab'}, (
        'The joint report must retain the individual neutron and X-ray rows'
    )


def test_stages_keep_accepted_parameters_and_bound_the_objective(tmp_path):
    require_entry_point()
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    report = project.fit_sequence()
    accepted = set()
    for stage in report['stages']:
        if stage['status'] != 'accepted':
            continue
        subset = set(stage['accepted_subset'])
        assert accepted <= subset, 'A later stage must retain every previously accepted parameter'
        before, after = stage['wss_before'], stage['wss_after']
        assert math.isfinite(after) and after <= before + 1e-12 * max(1.0, before), (
            'An accepted stage or reduced retry must keep the finite weighted objective in bounds'
        )
        pair = stage['largest_correlation']
        if pair is not None and abs(pair['r']) > 0.95:
            assert stage['undone'] and stage['retry_count'] == 1, (
                'A strong signed correlation must undo the attempted stage and retry once'
            )
            assert len(set(pair['paths']) & subset) <= 1, (
                'The accepted retry may contain at most one member of the offending pair'
            )
        accepted = subset
    assert accepted, (
        'The fixture must exercise the stage advance rule on at least one fitted group'
    )
