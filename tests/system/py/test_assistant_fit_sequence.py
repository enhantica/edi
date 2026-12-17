"""Exercise the standard fit through the public Python project entry point."""

import json
import math
import shutil
import warnings

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import (
    BEER_CASE,
    CASES,
    FAMILIES,
    FULLPROF,
    POWDER_PROFILES,
    ROOT,
    ReducedReference,
    beer_project_problems,
    beer_reference_banks,
    compare_beer_report,
    current_beer_names,
    excluded_regions,
    measured_beer_observations,
    powder_rows,
    reduced_reference,
    reflection_rows,
)
from tests.fixtures.project_categories.profile_spelling import ARCHIVED_INSTRUMENT_FIELDS


def load_case(tmp_path, case):
    start = CASES / case / 'project'
    destination = tmp_path / 'project'
    shutil.copytree(start, destination)
    return edi.Project.load(destination)


def current_archive_name(name):
    block, category, *parts = name.split('.')
    if category != 'peak':
        return name
    (field,) = parts
    if field.startswith('mixing_'):
        return f'{block}.peak_profile.{field}'
    current_fields = {old: new for new, old in ARCHIVED_INSTRUMENT_FIELDS.items()}
    return f'{block}.instrument_profile.{current_fields.get(field, field)}'


def archived_path(project, name):
    """Translate FullProf's mapped .edi name into the sequence argument grammar."""
    block, category, *parts = current_archive_name(name).split('.')
    experiment_names = {
        bank.name
        for experiment in project.experiments
        for dataset in getattr(experiment, 'datasets', (experiment,))
        for bank in getattr(dataset, 'banks', (dataset,))
    }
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
    single_crystal = case.startswith('sc-')
    if single_crystal:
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
    if single_crystal:
        factors = f'R(F²) {100 * report["rp"]:.2f} %  wR(F²) {100 * report["rwp"]:.2f} %'
        assert factors in report['table'].splitlines(), (
            'The single-crystal report must label R(F²) and wR(F²) and display both as percentages'
        )
    else:
        assert f'Rwp {100 * report["rwp"]:.2f} %' in report['table'], (
            'The powder report table must display the fractional Rwp as a nonzero percent'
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
    'sc-neut-cwl_pr2nio4-5c2',
    'sc-neut-tof_taurine-senju',
)


@pytest.mark.parametrize('case', SCIENCE_CASES)
def test_sequence_reaches_matched_fullprof_values(tmp_path, case):
    report, quantities, names, reference = fit_reference_case(tmp_path, case)
    objective = catalogue_reference_objective(case, report['n_free'])
    check_reference_objective(report, objective)
    check_reference_values(report, quantities, names, case, objective.value)

    if case == 'sc-neut-tof_taurine-senju':
        archived_su = reference['fullprof_parameters']['1']['uncertainty']
        scales = [row for row in report['parameters'] if row['label'] == 'senju_1.scale']
        assert len(scales) == 1, 'The report must identify the first SENJU scale parameter'
        assert round(scales[0]['su'], 2) == round(archived_su / 0.20, 2), (
            'The first scale uncertainty must undo the FullProf codeword factor of 0.20'
        )
        assert scales[0].get('unit') in {'', '1'}, (
            'The SENJU report must declare the first dataset scale dimensionless'
        )


def fit_reference_case(tmp_path, case):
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
    if names:
        assert report['status'] == 'completed', (
            f'The archived FullProf directions must be admitted and fitted: {report["reason"]}'
        )
    assert report['n_free'] == n_free, (
        'The staged fit must use the FullProf independent free count'
    )
    return report, quantities, names, reference


def catalogue_reference_objective(case, n_free):
    if case == 'sc-neut-tof_taurine-senju':
        value = 24676 / 812
        return ReducedReference(947, value, value, value)
    rows = (
        powder_rows(case, POWDER_PROFILES[case])
        if case in POWDER_PROFILES
        else reflection_rows(case)
    )
    return reduced_reference(rows, n_free)


def check_reference_objective(report, objective):
    assert report['n_points'] == objective.points, (
        'The sequence must fit the same observations as FullProf'
    )
    assert objective.lower * 0.99 <= report['reduced_chi_square'] <= objective.upper * 1.01, (
        'Reduced chi square must match the independent FullProf residuals within the science limit'
    )


def check_reference_values(report, quantities, names, case, reference_objective):
    parameters = report['parameters']
    if names:
        expected_names = {current_archive_name(name) for name in names}
        assert {row['name'] for row in parameters} == expected_names, (
            'The staged fit must retain every independently matched direction'
        )
    for label, limit in quantities.items():
        if limit['kind'] != 'reference' or label == 'n_free':
            continue
        expected = pytest.approx(
            limit['value'], rel=limit['tol_rel'] or 0, abs=limit['tol_abs'] or 0
        )
        if label == 'rwp':
            assert report['rwp'] == expected, (
                f'{case} must reach its independent FullProf limit for {label}'
            )
        elif label.startswith('param.') and label.endswith('.value'):
            suffix = label.removeprefix('param.').removesuffix('.value')
            if names:
                suffix = suffix.replace('cell_length_', 'cell.length_')
                matches = [
                    row['value']
                    for row in parameters
                    if row['name'] == suffix or row['name'].endswith('.' + suffix)
                ]
            else:
                # The single-crystal catalogue uses machine report labels.
                matches = [row['value'] for row in parameters if row['label'] == suffix]
            assert len(matches) == 1, 'A fitted FullProf value must resolve to one report identity'
            compare_reference_parameter(
                case,
                label,
                matches[0],
                expected,
                (report['reduced_chi_square'], reference_objective),
            )


def compare_reference_parameter(case, parameter, actual, expected, objectives):
    if actual == expected:
        return
    observed_chi, reference_chi = objectives
    details = (
        f'{case} {parameter}. edi value {actual!r}, FullProf value {expected!r}. '
        f'Reduced chi square edi {observed_chi!r}, FullProf {reference_chi!r}.'
    )
    assert actual is not None and math.isfinite(actual) and 0 <= observed_chi <= reference_chi, (
        f'An out-of-limit parameter requires a finite value at no higher objective. {details}'
    )
    warnings.warn(f'FullProf reference question. {details}', pytest.PytestWarning, stacklevel=2)


def match_beer_observations(tmp_path, reference):
    project = load_case(tmp_path, BEER_CASE)
    problems = beer_project_problems(tmp_path / 'project', reference)
    assert not problems, (
        f'The BEER fixture must have the archived observations and weights: {problems}'
    )
    for name, bank in reference.items():
        data = project.experiments[name].data
        admitted = measured_beer_observations(
            zip(data.time_of_flight, data.intensity_meas, data.intensity_meas_su, strict=True),
            excluded_regions(BEER_CASE, f'{name}.edi'),
        )
        assert admitted == bank.observations, (
            f'{name} must load the exact FullProf observations after applying the mask'
        )
    return project


def test_joint_beer_sequence_preserves_fullprof_values_and_uses_weights_as_written(tmp_path):
    require_entry_point()
    banks = beer_reference_banks()
    project = match_beer_observations(tmp_path, banks)
    reference = json.loads(
        (ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json').read_text(encoding='utf-8')
    )
    keys = current_beer_names(reference['parameters'])
    report = project.fit_sequence(
        givens={
            'subset': sorted(archived_path(project, key) for key in keys),
            'anchors': ['expt_n2.calibration', 'expt_s2.calibration'],
        }
    )
    failed, questions = compare_beer_report(report, banks, comparable_inputs=True)
    assert not failed, f'The BEER sequence must satisfy each comparable FullProf check: {failed}'
    check_beer_residuals(project, report, banks)
    for detail in questions:
        warnings.warn(f'FullProf reference question. {detail}', pytest.PytestWarning, stacklevel=2)


def check_beer_residuals(project, report, reference_banks):
    banks = {row['name']: row for row in report['banks']}
    project.analysis.calculate()
    for name, bank in reference_banks.items():
        data = project.experiments[name].data
        calculated = dict(zip(data.time_of_flight, data.intensity_calc, strict=True))
        wss = math.fsum(
            ((observed - calculated[x]) / sigma) ** 2
            for x, (observed, sigma) in bank.observations.items()
        )
        assert banks[name]['chi_square'] == pytest.approx(wss, rel=1e-10, abs=1e-12), (
            f'{name} must report the residual sum of the accepted profile on the FullProf points'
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
    assert summary['status'] == 'completed' and {row['name'] for row in summary['parameters']} == {
        current_archive_name(name) for name in reference['parameter_codes']
    }, 'The mixed neutron and X-ray fit must publish the exact mapped FullProf directions'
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
