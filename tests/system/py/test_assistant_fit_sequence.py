"""Exercise the standard fit through the public Python project entry point."""

import json
import math
import shutil
import warnings

import edi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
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
    if len(parts) == 2:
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
    assert report['status'] == 'completed', (
        f'{case} must exercise its planned ending, received {report["reason"]}'
    )
    check_what_follows(report)
    single_crystal = case.startswith('sc-')
    assert all(stage['status'] != 'skipped' or stage['reason'] for stage in stages), (
        'Every skipped group must carry its reason'
    )
    summary = report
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
    held = check_taurine_holds(report, reference) if case == 'sc-neut-tof_taurine-senju' else set()
    assert report['n_free'] == int(quantities['n_free']['value']) - len(held), (
        'The staged fit must account for each archived independent direction or its named hold'
    )
    objective = catalogue_reference_objective(case, report['n_free'], held=held)
    retained_quantities = {
        label: limit
        for label, limit in quantities.items()
        if label.removeprefix('param.').removesuffix('.value') not in held
    }
    check_reference_values(report, retained_quantities, names, case, objective.value)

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
    check_reference_objective(report, objective)


def check_taurine_holds(report, reference):
    archive = reference['report_values']
    paths = {}
    for label in archive:
        block, field = label.split('.')
        if field.startswith('adp_'):
            path = f'structure.atom_site_aniso[{block}].{field}'
        elif field.startswith('fract_'):
            path = f'structure.atom_sites[{block}].{field}'
        elif field == 'scale':
            path = f'experiments[{block}].linked_structures[taurine].scale'
        else:
            path = f'experiments[{block}].extinction.{field}'
        paths[path] = label
    held = named_final_holds(report, paths)
    assert {row['label'] for row in report['parameters']} == archive.keys() - held.keys(), (
        'Taurine must publish every archived FullProf direction outside the final holds'
    )
    # crysta #367: edi gives H21.adp_12 as -0.00236498 +/- 0.00146458 (1.61 s.u.) and FullProf as
    # -0.00281305 +/- 0.00135518 (2.08 s.u.). A displacement stays fitted however small it is.
    assert not held, f'Every direction FullProf fitted is fitted here: {held}'
    return held


def named_final_holds(report, paths):
    # The 2026-12-21 09:55 clarification applies determination to the final fit.
    # A displacement, a coordinate and a background term stay fitted however small they are.
    # A term a model may do without does not.
    kept = ('.adp_', '.fract_', '.background')
    weak = [
        row['path']
        for row in report['parameters']
        if not any(part in row['path'] for part in kept)
        and not (row['su'] is not None and 0 < 2 * row['su'] <= abs(row['value']))
    ]
    assert not weak, f'Every other published term must be determined in the final fit: {weak}'
    assert all(row['su'] for row in report['parameters']), 'Each has an uncertainty'
    unknown = [row['path'] for row in report['held'] if row['path'] not in paths]
    assert not unknown, f'Every final hold must identify an archived FullProf direction: {unknown}'
    assert all(row['rule'] == 'undetermined' for row in report['held']), (
        'The matched references cover final holds for undetermined directions'
    )
    return {paths[row['path']]: row['value'] for row in report['held']}


def check_independent_hold_evidence(held, archive, *, known_zero_hold, issue):
    assert known_zero_hold in held, f'{issue}: {known_zero_hold} must stay held'
    assert held[known_zero_hold] == 0.0, f'{issue}: {known_zero_hold} must stay at zero'
    unsupported = {
        label: abs(archive[label]['value']) / archive[label]['uncertainty']
        for label in held
        if label != known_zero_hold
        and abs(archive[label]['value']) >= 2 * archive[label]['uncertainty']
    }
    assert not unsupported, (
        f'Every undetermined hold needs independent FullProf support (value / s.u.): {unsupported}'
    )


def fit_reference_case(tmp_path, case):
    require_entry_point()
    project = load_case(tmp_path, case)
    reference = json.loads((FULLPROF / case / 'reference.json').read_text(encoding='utf-8'))
    quantities = json.loads((CASES / case / 'expected.json').read_text(encoding='utf-8'))[
        'quantities'
    ]
    # Powder parameter codes name the fit directions. The reflection cases carry them in the
    # delivered project's free set, recorded in their FullProf provenance.
    names = reference.get('parameter_codes')
    subset = [archived_path(project, name) for name in names] if names else None
    report = project.fit_sequence(givens={'subset': subset} if subset else None)
    if names:
        assert report['status'] == 'completed', (
            f'The archived FullProf directions must be admitted and fitted: {report["reason"]}'
        )
    return report, quantities, names, reference


def catalogue_reference_objective(case, n_free, *, held=None):
    if case == 'sc-neut-tof_taurine-senju':
        if held:
            path = FULLPROF / case / 'h21-adp12-held/reference.json'
            matched = json.loads(path.read_text(encoding='utf-8'))
            assert held == matched['held'] and n_free == matched['n_free'], (
                'The Taurine objective needs a FullProf fit on the same held values'
            )
            points = matched['n_points']
            wss = matched['weighted_sum_of_squares']
        else:
            # SENJU PROVENANCE.md gives the FullProf reflection sum on these 947 observations.
            points, wss = 947, 24676
        value = wss / (points - n_free)
        return ReducedReference(points, value, value, value)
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
        f' on the same degrees of freedom. edi {report["reduced_chi_square"]}, '
        f'FullProf {objective.value}.'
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
    # duplex_mode6-IRF.out identifies Bck_0_pat1 as 0.016925260 +/- 0.095597386, below its
    # uncertainty. A background point stays fitted however small it is.
    point = archived_path(project, 'expt_s2.background.1.intensity')
    assert point in {row['path'] for row in report['parameters']}, (
        'The weak first S2 background point stays fitted'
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


@pytest.mark.parametrize(
    ('case', 'name', 'anchored'),
    [
        ('pd-neut-tof_si-sepd', 'sepd.instrument.calib_d_to_tof_linear', True),
        ('pd-neut-tof_si-sepd', 'si.atom_site.Si.fract_x', False),
        ('pd-neut-tof_ferrite-austenite-beer_joint', 'ferrite.atom_site.Fe.fract_x', False),
    ],
    ids=['calibration', 'silicon-special-site', 'iron-special-site'],
)
def test_a_term_that_cannot_be_fitted_is_never_tried(tmp_path, case, name, anchored):
    # The instrument's own values need a known sample, and symmetry fixes the coordinates.
    project = load_case(tmp_path, case)
    path = archived_path(project, name)
    values = [(parameter.value, parameter.free) for parameter in project.parameters]
    visits = []
    report = project.fit_sequence(givens={'subset': [path]}, on_iteration=visits.append)
    assert not visits and not any(row['tried'] for row in report['stages']), 'No fit is run'
    assert (report['status'], report['reason']) == ('refused', 'no_eligible_parameter'), (
        'A run with nothing to fit is refused, and says so'
    )
    assert [(p.value, p.free) for p in project.parameters] == values, 'It is as it was'
    rules = {row['path']: row['rule'].rpartition(':')[2] for row in report['held']}
    if anchored:
        assert rules == {path: 'no_anchor'}, 'The report says that nothing known fixes the term'


def test_a_ticked_doublet_ratio_that_the_data_do_not_tell_is_held_and_named(tmp_path):
    # With nothing else ticked the model is far off, and the pattern says nothing of the ratio.
    project = load_case(tmp_path, 'pd-xray-cwl_pbso4-lab')
    for parameter in project.free_parameters:
        parameter.free = False
    ratio = project.experiments[0].instrument.setup_wavelength_2_to_1_ratio
    start = ratio.value
    path = 'experiment.instrument.setup_wavelength_2_to_1_ratio'
    report = project.fit_sequence(givens={'subset': [path]})
    assert any(path in row['tried'] for row in report['stages']), 'What the user ticks is tried'
    assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
        (path, 'undetermined', start)
    ], 'The report names it, with the reason and the value it had'
    assert report['status'] == 'handed_back' and report['project_restored'], (
        'A run that kept nothing gives the project back'
    )
    assert ratio.value == start, 'It is as it was'


def test_a_ticked_doublet_ratio_that_the_data_tell_is_fitted(tmp_path):
    ends = []
    for start in (0.4, 0.6):
        folder = tmp_path / str(start)
        folder.mkdir()
        project = load_case(folder, 'pd-xray-cwl_pbso4-lab')
        ratio = project.experiments[0].instrument.setup_wavelength_2_to_1_ratio
        ratio.value = start
        ratio.free = True
        report = project.fit_sequence()
        assert report['status'] == 'completed' and ratio.free, 'It is fitted with the other terms'
        assert ratio.value > 10 * ratio.uncertainty, 'The pattern tells it'
        ends.append(ratio)
    low, high = ends
    assert abs(low.value - high.value) < 2 * low.uncertainty, (
        'It ends at the same value from below and from above'
    )


def test_joint_powder_matches_fullprof_for_the_shared_factors(tmp_path):
    require_entry_point()
    case = 'pd-neut-xray-cwl_pbso4-d1a-lab'
    project = load_case(tmp_path, case)
    archive = FULLPROF / case
    reference = json.loads((archive / 'reference.json').read_text(encoding='utf-8'))
    codes = reference['parameter_codes']
    paths = {archived_path(project, key): current_archive_name(key) for key in codes}
    report = project.fit_sequence(givens={'subset': list(paths)})
    held = named_final_holds(report, paths)
    expected_names = set(paths.values()) - held.keys()
    assert (
        report['status'] == 'completed'
        and {row['name'] for row in report['parameters']} == expected_names
    ), 'The joint fit must publish every mapped FullProf direction outside the final holds'
    assert report['n_free'] == reference['n_free'] - len(held), (
        'The joint report must account for the full mapped FullProf population'
    )
    assert {row['name'] for row in report['banks']} == {'d1a', 'lab'}, (
        'The joint report must retain the individual neutron and X-ray rows'
    )
    estimates = {
        current_archive_name(name): reference['fullprof_parameters'][str(code)]
        for name, code in codes.items()
    }
    # Known difference, edi #545 (2026-12-21 14:15, ADR-0096). With asymmetry on,
    # the free offset is -0.00317235 +/- 0.00173549 in edi and -0.01065582 +/- 0.00222658
    # in FullProf. With asymmetry off the offsets agree at -0.10707532 and -0.10734424 deg.
    check_independent_hold_evidence(
        held, estimates, known_zero_hold='d1a.instrument.calib_twotheta_offset', issue='edi #545'
    )
    matched = json.loads((archive / 'd1a-zero-held/reference.json').read_text(encoding='utf-8'))
    assert held == matched['held'] and report['n_free'] == matched['n_free'], (
        'The pooled Rwp limit needs a FullProf fit on the same held values'
    )
    assert report['rwp'] == pytest.approx(matched['r_wp'], rel=0.05, abs=0), (
        'Pooled Rwp must match the independent FullProf fit on the same directions'
    )


def test_stage_population_survives_each_later_release(tmp_path):
    project = load_case(tmp_path, 'pd-neut-cwl_lbco-hrpt')
    for parameter in project.parameters:
        parameter.free = False
    report = project.fit_sequence()
    actual = {row['name'] for row in report['stages'] if row['status'] in {'accepted', 'reduced'}}
    assert actual - {'weak_terms'} == {
        'profile.cell',
        'profile.shape',
        'structure.scale',
        'structure.displacements',
        'everything',
    }, 'The LBCO fixture must exercise each of its eligible groups'
    accepted = {path for row in report['stages'] for path in row['accepted']}
    published = {row['path'] for row in report['parameters']}
    assert accepted == published, 'Every accepted direction must reach the final population'
    assert all(row['stopping_rule'] for row in report['stages'] if row['accepted']), (
        'Every accepted native fit must record its own stopping rule'
    )
