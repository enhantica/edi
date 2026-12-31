"""Keep historical regression and current-default backend checks in their own conditions."""

import copy
import hashlib
import json
import math
import shutil
from pathlib import Path

import gemmi

from tests.fixtures.e04_t11_wasm import iteration_domains
from tests.fixtures.e04_t11_wasm.cli_domains import fields
from tests.fixtures.metadata_transition import fast_descent_pins, pin_sources
from tests.fixtures.stop_defaults import retention
from tests.fixtures.web_parallel import numeric
from tools.checks import cli_projects
from tools.testing.project_fixtures import fixed_source_path

HISTORICAL = {'descent': 'ladder', 'stop_rules': 'chi_square_change'}
HISTORICAL_TOLERANCE = 1e-6
_LBCO = 'docs/user/cli/pd-neut-cwl_lbco-hrpt/project'
# The five-bank fit is compared at a tight stop. Its own stop leaves it 0.045 s.u. short of the
# minimum, so the place it ended at depended on the route the engine took.
TIGHT_STOPS = {
    'ncaf': {
        'ncaf-tight-stop.json': '4824f6833b498b077106b5a63aa808587fd7f4e39b030862f17f994906cf804c',
        'ncaf-tight-stop-report.txt': (
            'e48e2732d8569dd54d25c8edfcd74457eb7105f118e3be006b032f681e6defef'
        ),
    },
}


# Existing accepted CLI references; hashes bind their complete quantities and provenance.
CURRENT_REFERENCES = {
    _LBCO: {
        'expected.json': 'b89875d83f247a48f60fa5cbe0056ef2917a7a366375d01402fa570862b022b5',
        'PROVENANCE.md': '90b455d5331bbd17a104732786f78e15b2cf62680cce4115246bd0a9d3276d4a',
        'quantities': '833b2d42dde4118eb3132e2ffb1ec76005163c66a8ccf199c8446ad5fe84f67b',
    },
    'docs/user/cli/pd-neut-tof_ncaf-wish/project': {
        'expected.json': '087d6d65e541fd4fdb27626bc49f5e58a239df68a9d4055d1413b2be8452fd59',
        'PROVENANCE.md': 'e337c12c9bf7160a139fe4236a04a22d2e7dca4aa59139eb5fe9636c32bb89ee',
        'quantities': '30ab78c5fbaf1b256407b7e279371fe0a4631bbe1af9c0446fed8de19fc414be',
    },
}
NCAF = 'docs/user/cli/pd-neut-tof_ncaf-wish/'
# Whole-document digests from edi 4e7b729cb. Reverse only its bank-layout annotations.
NCAF_BANK_DOCUMENTS = {
    NCAF + 'expected.json': (
        'a3a886821a50d483235ca810d5f9a37c9a012eccdc874ff12ce7054927fd301a',
        b',\n    "bank_blocks": "project/experiments/wish.edi"',
    ),
    NCAF + 'PROVENANCE.md': (
        '7f3d85660e778030c3e45e386c4b7a2df5398a757f7cc2de8c23d0ab8b9da19c',
        (
            b'\n## Experiment and banks\n\n'
            b'The WISH experiment is stored in `project/experiments/wish.edi`. '
            b'Its bank blocks are\n'
            b'`wish_1_10`, `wish_2_9`, `wish_3_8`, `wish_4_7`, `wish_5_6`. Their block IDs '
            b'still identify the bank-specific settings\n'
            b'and parameters in the analysis and fit results.\n'
        ),
    ),
}


def reference_binding(fixture):
    """Select a closed existing reference owner, never a caller-supplied reference digest."""
    binding = CURRENT_REFERENCES.get(fixture.get('project'))
    if binding is None:
        raise ValueError('Current reference has no declared catalogue input owner')
    return binding


def before_bank_layout(name, data):
    data = fast_descent_pins.previous_bytes(name, data)
    row = NCAF_BANK_DOCUMENTS.get(name)
    if row is not None and hashlib.sha256(data).hexdigest() == row[0]:
        if data.count(row[1]) != 1:
            raise ValueError('Current reference must have its exact bank-layout annotation')
        return data.replace(row[1], b'', 1)
    return data


def current_references(fixture, source):
    """Authenticate complete current reference and provenance bytes before capture."""
    binding = reference_binding(fixture)
    observed = {}
    for name in ('expected.json', 'PROVENANCE.md'):
        actual = (source.parent / name).read_bytes()
        observed[name] = hashlib.sha256(actual).hexdigest()
        relative = fixture['project'].removesuffix('/project') + '/' + name
        try:
            original = pin_sources.previous_bytes(
                relative, retention.previous_bytes(relative, before_bank_layout(relative, actual))
            )
        except (AssertionError, ValueError) as error:
            raise ValueError(
                'Current reference or provenance differs from its declared hash'
            ) from error
        if hashlib.sha256(original).hexdigest() != binding[name]:
            raise ValueError('Current reference or provenance differs from its declared hash')
    return observed


def tight_stop(root, case, fixture, raw):
    """Put the reference made at a tight stop in place of a capture that ended on the way."""
    files = TIGHT_STOPS.get(case)
    if files is None:
        return fixture, raw
    directory = root / 'tests/fixtures/e04_t11_wasm/catalogue_scientific'
    for name, digest in files.items():
        if hashlib.sha256((directory / name).read_bytes()).hexdigest() != digest:
            raise ValueError('The tight-stop reference differs from its declared hash')
    record = json.loads((directory / f'{case}-tight-stop.json').read_text())
    fit = record['fit']
    if any(record[key] != fixture[key] for key in ('project', 'project_sha256')) or any(
        fit[key] != raw[key] for key in ('labels', 'n_data')
    ):
        raise ValueError('The tight-stop reference must belong to the same input and columns')
    start_and_finish = {
        **fixture['native_start_and_finish'],
        'final_reduced_chi_square': fit['reduced_chi_square'],
        'iterations': fit['iterations'],
        'rwp': fit['rwp'],
    }
    return (
        {**fixture, 'native_start_and_finish': start_and_finish},
        {**fit, 'chi_square_tolerance': record['chi_square_tolerance']},
    )


def historical_tolerance(old, declared=None):
    """The stop of the historical run: the reference's, else the project's, else the old one."""
    return old.get('chi_square_tolerance') or declared or HISTORICAL_TOLERANCE


def compares_iterations(old):
    """At a tight stop the count only says which route the engine took to the same minimum.

    The engines before and after the route change need 22 and 14 iterations there and end
    1.2e-6 s.u. apart. At a loose stop the count does say where the fit ended.
    """
    return 'chi_square_tolerance' not in old


def stop_reach(old):
    """How far apart, in s.u., two fits may end that both stopped at the tight stop.

    A step of z s.u. from the minimum raises the total chi-square by z squared times the
    reduced chi-square, a relative change of z squared over the degrees of freedom. The last
    step of a fit that stops at a relative change t is therefore at most sqrt(t * dof), and a
    fit whose steps at least halve has no more than that left to go. Two fits: twice that.
    """
    if 'chi_square_tolerance' not in old:
        return 0.0
    freedom = old['n_data'] - len(old['labels'])
    return 2 * math.sqrt(old['chi_square_tolerance'] * freedom)


def historical(fixture, raw, report):
    """Authenticate a real execution of the captured solver's stopping conditions."""
    trace = raw.get('iteration_domain', {})
    conditions = trace.get('conditions', {})
    if (
        conditions != {**HISTORICAL, 'max_iterations': 1000}
        or type(conditions.get('max_iterations')) is not int
    ):
        raise ValueError('Historical execution changed its declared solver conditions')
    record, rows = iteration_domains.history(report, 1000)
    expected = {
        'descent': HISTORICAL['descent'],
        'stopping_rule': HISTORICAL['stop_rules'],
        'multistart_prune': 'false',
        **dict.fromkeys(iteration_domains.WORK_FIELDS[:-1], '0'),
        'multistart_survivor': 'none',
    }
    if (
        any(record.get(key) != value for key, value in expected.items())
        or type(raw.get('iterations')) is not int
        or raw['iterations'] != len(rows)
    ):
        raise ValueError('Historical execution report differs from its real solver conditions')
    iteration_domains.compare_callbacks(trace.get('callbacks'), rows, fixture)


def retained_reference_document(fixture, expected):
    name = fixture['project'].removesuffix('/project') + '/expected.json'
    retained = (cli_projects.ROOT / fixed_source_path(name)).read_bytes()
    if json.dumps(expected, sort_keys=True, allow_nan=False) == json.dumps(
        json.loads(retained), sort_keys=True, allow_nan=False
    ):
        return json.loads(retention.previous_bytes(name, before_bank_layout(name, retained)))
    return copy.deepcopy(expected)


def current(fixture, old, raw, report, selected, expected):
    """Retain the whole raw population and the existing independent CLI references."""
    binding = reference_binding(fixture)
    original = retained_reference_document(fixture, expected)
    annotated = original.get('source', {}).pop('pins', None)
    if annotated is not None:
        name = fixture['project'].removesuffix('/project') + '/expected.json'
        archived = pin_sources.rows().get(name)
        if archived is None or annotated != archived['metadata']:
            raise ValueError('Current reference annotation differs from its committed source')
    digest = hashlib.sha256(
        json.dumps(original, sort_keys=True, allow_nan=False).encode()
    ).hexdigest()
    if digest != binding['quantities']:
        raise ValueError('Current reference quantities differ from their declared hash')
    iteration_domains.current(fixture, raw, report)
    record = fields(report)
    wanted = {}
    for column, path in selected.items():
        label = old['labels'][column]
        for name, public in (('value', 'values'), ('uncertainty', 'uncertainty')):
            wanted[f'param.{label}.{name}'] = raw[public][path]
    if {key for key in record if key.startswith('param.')} != wanted.keys():
        raise ValueError('Current FULL report changed the complete raw parameter population')
    for key, value in wanted.items():
        actual = iteration_domains.number(record[key])
        su = key.endswith('.uncertainty')
        if not math.isclose(
            actual,
            value,
            rel_tol=numeric._UNCERTAINTY_RELATIVE if su else fixture['relative_tolerance'],
            abs_tol=numeric._UNCERTAINTY_ABSOLUTE if su else fixture['absolute_tolerance'],
        ):
            raise ValueError('Current FULL report differs from its raw fitted value or SU')
    initial = raw.get('initial_reduced_chi_square')
    if type(initial) not in {int, float} or not math.isclose(
        initial,
        fixture['native_start_and_finish']['initial_reduced_chi_square'],
        rel_tol=fixture['relative_tolerance'],
        abs_tol=fixture['absolute_tolerance'],
    ):
        raise ValueError('Current execution changed the original initial chi-square')
    if expected.get('schema') != 1 or not expected.get('quantities'):
        raise ValueError('Current execution requires the existing independent CLI references')
    for key, specification in expected['quantities'].items():
        if key not in record or cli_projects._deviations(key, specification, float(record[key])):
            raise ValueError('Current fit differs from its existing CLI reference: ' + key)


def qualify_historical_report(fixture, old, report):
    """Compare observable historical WASM operands directly to every frozen column."""
    record, rows = iteration_domains.history(report, 1000)
    n = len(old['labels'])
    wanted = {
        'status': 'done',
        'converged': 'true',
        'descent': HISTORICAL['descent'],
        'stopping_rule': HISTORICAL['stop_rules'],
        'multistart_prune': 'false',
        **dict.fromkeys(iteration_domains.WORK_FIELDS[:-1], '0'),
        'multistart_survivor': 'none',
        'n_free': str(n),
        'n_points_fitted': str(old['n_data']),
    }
    if compares_iterations(old):
        wanted['iterations'] = str(old['iterations'])
    if any(record.get(key) != value for key, value in wanted.items()) or record[
        'iterations'
    ] != str(len(rows)):
        raise ValueError('Historical WASM report changed its original condition or population')
    if len(old['values']) != n or len(old['covariance']) != n * n:
        raise ValueError('Historical WASM comparison requires every original covariance column')
    parameters, reach = {}, {}
    for column, label in enumerate(old['labels']):
        diagonal = old['covariance'][column * n + column]
        if diagonal < 0:
            raise ValueError('Historical WASM covariance diagonal must be nonnegative')
        parameters[f'param.{label}.value'] = old['values'][column]
        parameters[f'param.{label}.uncertainty'] = math.sqrt(diagonal)
        for part in ('value', 'uncertainty'):
            reach[f'param.{label}.{part}'] = stop_reach(old) * math.sqrt(diagonal)
    if {key for key in record if key.startswith('param.')} != parameters.keys():
        raise ValueError('Historical WASM report lost an original value or SU column')
    parameters['reduced_chi_square'] = fixture['native_start_and_finish'][
        'final_reduced_chi_square'
    ]
    parameters['rwp'] = fixture['native_start_and_finish']['rwp']
    for key, expected in parameters.items():
        actual = iteration_domains.number(record[key])
        su = key.endswith('.uncertainty')
        relative = numeric._UNCERTAINTY_RELATIVE if su else fixture['relative_tolerance']
        absolute = numeric._UNCERTAINTY_ABSOLUTE if su else fixture['absolute_tolerance']
        allowed = max(relative * abs(expected), absolute) + reach.get(key, 0.0)
        if abs(actual - expected) > allowed:
            raise ValueError(
                'Historical WASM value or SU differs from its original anchor: ' + key
            )


def vehicle(source, destination, tolerance=None):
    """Copy exact catalogue bytes, changing only the historically backed solver declarations."""
    source, destination = Path(source), Path(destination)
    original = {
        path.relative_to(source).as_posix(): path.read_bytes()
        for path in source.rglob('*')
        if path.is_file()
    }
    analysis = 'analysis/analysis.edi'
    if analysis not in original:
        raise ValueError('Historical vehicle needs the original analysis declarations')
    block = gemmi.cif.read_string(
        'data_historical_vehicle\n' + original[analysis].decode('utf-8')
    ).sole_block()
    selectors = {'_minimizer.descent', '_minimizer.stop_rules', '_minimizer.stop_rule'}
    for item in block:
        tags = (
            [item.pair[0]]
            if item.pair is not None
            else item.loop.tags
            if item.loop is not None
            else []
        )
        if any(tag.lower() in selectors for tag in tags):
            raise ValueError('Historical vehicle cannot override an explicit source solver')
    suffix = b'\n_minimizer.descent ladder\n_minimizer.stop_rules chi_square_change\n'
    if not block.find_value('_minimizer.max_iterations'):
        suffix += b'_minimizer.max_iterations 1000\n'
    declared = block.find_value('_minimizer.chi_square_tolerance')
    text = original[analysis]
    if tolerance is not None and declared:
        line = b'_minimizer.chi_square_tolerance ' + declared.encode()
        if text.count(line) != 1:
            raise ValueError('Historical vehicle needs one declared chi-square stop to replace')
        text = text.replace(line, f'_minimizer.chi_square_tolerance {tolerance:g}'.encode())
    elif not float(declared or '0'):
        suffix += (
            f'_minimizer.chi_square_tolerance {tolerance or HISTORICAL_TOLERANCE:g}\n'.encode()
        )
    shutil.copytree(source, destination)
    (destination / analysis).write_bytes(text + suffix)
    actual = {
        path.relative_to(destination).as_posix(): path.read_bytes()
        for path in destination.rglob('*')
        if path.is_file()
    }
    if actual != {**original, analysis: text + suffix}:
        raise ValueError('Historical vehicle changed an input outside its solver declarations')
