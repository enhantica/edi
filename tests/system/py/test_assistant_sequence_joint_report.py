"""Check raw residual arithmetic at the production joint report boundary."""

import math
import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import ROOT

NUMBER = r'[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?'


def background_reference(first, second):
    def observations(text):
        rows = text.split('_data.intensity_meas_su\n', 1)[1].splitlines()
        return [tuple(map(float, row.split())) for row in rows if row.strip()]

    bank_rows = observations(first)
    second_rows = observations(second)
    # The fixture ties the quadratic coefficient to a - b, fixes b = 1, and has zero phase scale.
    # The bank polynomial is a(1 + u²) + u - u², with u = x/40 - 1.
    terms = [(x / 40 - 1, measured, sigma) for x, measured, sigma in bank_rows]
    linear = [(1 + u**2, measured - u + u**2, sigma) for u, measured, sigma in terms]
    intercept = math.fsum(basis * y / sigma**2 for basis, y, sigma in linear) / math.fsum(
        (basis / sigma) ** 2 for basis, _, sigma in linear
    )
    raw = {
        'bank': math.fsum(((y - intercept * basis) / sigma) ** 2 for basis, y, sigma in linear),
        'second': math.fsum(
            ((y - 5 - (x / 40 - 1) - 3 * (x / 40 - 1) ** 2) / sigma) ** 2
            for x, y, sigma in second_rows
        ),
    }
    return raw, (len(bank_rows), len(second_rows))


def stage_joint_background_fixture(tmp_path):
    source = ROOT / 'tests/fixtures/fit_quality/uncertainty'
    destination = tmp_path / 'project'
    shutil.copytree(source, destination)
    bank = destination / 'experiments/bank.edi'
    first = bank.read_text(encoding='utf-8')
    second = first.replace('data_bank', 'data_second', 1).replace('1 0 4()', '1 0 5()')
    second = second.rstrip().rsplit('\n', 1)[0] + '\n'
    bank.with_name('second.edi').write_text(second, encoding='utf-8')
    analysis = destination / 'analysis/analysis.edi'
    content = analysis.read_text(encoding='utf-8').replace(
        '_fitting_mode.type single', '_fitting_mode.type joint'
    )
    analysis.write_text(
        content + '\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 0.25\nsecond 0.75\n',
        encoding='utf-8',
    )
    return destination, background_reference(first, second)


def test_pooled_report_normalizes_joint_weights_over_fitted_points(tmp_path):
    destination, (raw, counts) = stage_joint_background_fixture(tmp_path)
    model = edi.Project.load(destination)
    report = model.fit_sequence(givens={'subset': ['experiments[bank].background[1].coef']})
    assert report['status'] == 'completed' and report['n_free'] == 1, (
        'The two-bank witness must publish one accepted background direction'
    )

    banks = {row['name']: row['chi_square'] for row in report['banks']}
    assert banks == pytest.approx(raw), 'Each bank must retain its unweighted analytic residual'
    bank_points, second_points = counts
    points = sum(counts)
    assert report['n_points'] == points and bank_points != second_points, (
        'Unequal fitted bank populations must make the point-weighted mean observable'
    )
    dof = points - 1
    weighted = 0.25 * raw['bank'] + 0.75 * raw['second']
    mean_weight = (0.25 * bank_points + 0.75 * second_points) / points
    expected = weighted / mean_weight / dof
    alternatives = ((raw['bank'] + raw['second']) / dof, weighted / dof, 2 * weighted / dof)
    assert all(not math.isclose(expected, other, rel_tol=1e-3) for other in alternatives), (
        'The witness must distinguish equal, absolute and bank-mean normalization'
    )
    assert report['reduced_chi_square'] == pytest.approx(expected, rel=1e-10, abs=1e-12), (
        'The pooled report must normalize weight ratios over fitted points and divide by N minus P'
    )


def test_unobservable_profile_terms_hand_back_when_covariance_is_missing(tmp_path):
    destination = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/fit_quality/uncertainty', destination)
    project = edi.Project.load(destination)
    peak = project.experiments[0].instrument_profile
    parameters = (peak.broad_lorentz_x, peak.broad_lorentz_y)
    before = tuple((parameter.value, parameter.free) for parameter in parameters)
    subset = [
        'experiment.instrument_profile.broad_lorentz_x',
        'experiment.instrument_profile.broad_lorentz_y',
    ]
    visits = []
    report = project.fit_sequence(
        givens={'subset': subset}, on_iteration=lambda record: visits.append(record.iteration)
    )
    profile = [row for row in report['stages'] if row['name'] == 'profile' and row['tried']]
    assert visits and profile and all(len(row['tried']) == 1 for row in profile), (
        'With zero phase scale, every Lorentzian test must release one invisible direction'
    )
    assert all(row['pair'] is None and not row['accepted'] for row in profile), (
        'A missing covariance cannot act as a zero correlation or make a direction determined'
    )
    closing = report.get('one_fit') or {}
    attempted = set(closing.get('tried', ())) | {term for row in profile for term in row['tried']}
    assert report['status'] == 'handed_back' and set(subset) <= attempted, (
        'With no observable selected direction, hand-back must account for both requested widths'
    )
    # A Lorentzian width of 0 is a pure Gaussian only where no fit varied its terms (ADR-0152).
    held = {entry['path']: entry['rule'] for entry in report['held']}
    assert held == dict.fromkeys(subset, 'physical_check:width_lorentz'), (
        'A fitted Lorentzian width that stays at zero is held by the width check, by name'
    )
    assert report['project_restored'] and (
        tuple((parameter.value, parameter.free) for parameter in parameters) == before
    ), 'A wholly unobservable subset must leave the pre-sequence numbers and flags intact'
    control = edi.Project.load(destination).fit_sequence(
        givens={'subset': ['experiment.background[1].coef', 'experiment.background[2].coef']}
    )
    (background,) = [row for row in control['stages'] if row['name'] == 'background']
    assert control['status'] == 'completed' and background['pair'] is not None, (
        'Observable background terms in the same measured fixture must yield a covariance pair'
    )


@pytest.fixture(scope='module')
def joint_start(tmp_path_factory):
    folder = tmp_path_factory.mktemp('sequence-start')
    project_path, (_, counts) = stage_joint_background_fixture(folder)
    experiment = project_path / 'experiments'
    raw = []
    for path, intercept in [(experiment / 'bank.edi', 4), (experiment / 'second.edi', 5)]:
        data = path.read_text(encoding='utf-8').split('_data.intensity_meas_su\n', 1)[1]
        rows = [tuple(map(float, line.split())) for line in data.splitlines() if line.strip()]
        # The input polynomial has a fixed origin of 40 and coefficients a, 1, 3.
        raw.append(
            math.fsum(
                ((y - intercept - (x / 40 - 1) - 3 * (x / 40 - 1) ** 2) / sigma) ** 2
                for x, y, sigma in rows
            )
        )
    project = edi.Project.load(project_path)
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence(givens={'subset': ['experiments[bank].background[1].coef']})
    points = sum(counts)
    weighted_mean = (0.25 * counts[0] + 0.75 * counts[1]) / points
    expected = (0.25 * raw[0] + 0.75 * raw[1]) / weighted_mean / (points - 1)
    assert (report['status'], report['n_points'], report['n_free']) == ('completed', points, 1), (
        'The report witness must add one free direction to the initially fixed calculation'
    )
    return report, expected, project


def test_sequence_json_uses_final_degrees_of_freedom_for_start(joint_start):
    report, expected, _project = joint_start
    assert report.get('reduced_chi_square_start') == pytest.approx(expected, rel=1e-10), (
        'JSON reports the independently weighted starting residual over final N minus P'
    )
    assert report['reduced_chi_square_start'] > report['reduced_chi_square'], (
        'Start and end describe different calculations on the same degrees of freedom'
    )


def test_sequence_text_shows_the_reduced_start_objective(joint_start):
    report, expected, _project = joint_start
    headlines = [
        line
        for line in report['table'].splitlines()
        if re.search(
            r'^ *(?:(?:start(?:ing)?|initial|before) +)?reduced +(?:chi[- ]square|χ²)',
            line,
            re.IGNORECASE,
        )
    ]
    starting_values = []
    for line in headlines:
        first, *end = re.split(r'→|->', line, maxsplit=1)
        if not end and not re.search(r'\b(start(?:ing)?|initial|before)\b', line, re.IGNORECASE):
            continue
        if numbers := re.findall(NUMBER, first):
            starting_values.append(float(numbers[0]))
    assert starting_values == pytest.approx([expected], rel=6e-4), (
        'The overall text report shows the same starting reduced objective at display precision'
    )


def test_start_objective_stays_out_of_the_saved_project(joint_start, tmp_path):
    _report, _expected, project = joint_start
    destination = tmp_path / 'saved-project'
    project.save_as(destination)
    files = list(destination.rglob('*.edi'))
    assert files and all(
        'reduced_chi_square_start' not in file.read_text(encoding='utf-8') for file in files
    ), 'Saving after a standard fit keeps the starting objective in the in-memory report only'
