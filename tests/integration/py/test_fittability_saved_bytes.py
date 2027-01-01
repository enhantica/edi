"""Main regression pins: exact inputs and numeric fitted outputs at parity precision."""

import base64
import csv
import importlib
import json
import re
import warnings
import zlib
from decimal import Decimal
from pathlib import Path

import gemmi
import pytest

from tests.conftest import corpus_case_dir
from tests.fixtures.cif_import_baseline.canonical_positions import (
    PRASEODYMIUM,
    SILICON,
    restore_representative,
)
from tests.fixtures.fittability.calculated_bytes import (
    reference_experiment,
    restore_calculated_reflections,
)
from tests.fixtures.fittability.position_spelling import check_source_spelling
from tests.fixtures.fittability.saved_field_rules import six_digits
from tests.fixtures.fittability.saved_reference import (
    FITTED_NAMES,
    fingerprints,
    fit_snapshot,
    historical_solver_record,
    snapshot,
    staged,
)
from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.project_categories.historical_bytes import (
    check_project_spacing,
    native_edi_bytes,
    prior_digest,
)
from tests.fixtures.project_categories.profile_spelling import profile_schema_five
from tests.fixtures.project_save import fit_identity, fit_scope
from tests.fixtures.project_save.authored_values import restore_frozen_spelling
from tools.testing.project_fixtures import fixed_source_path

ROOT = Path(__file__).resolve().parents[3]
API = 'edi'
REFERENCE = json.loads((ROOT / 'tests/fixtures/fittability/saved-main.json').read_text())

ORIGINAL = json.loads((ROOT / 'tests/fixtures/fittability/saved-before-rounded.json').read_text())
TRANSITIONS = json.loads(
    (ROOT / 'tests/fixtures/fittability/rounded-save-transitions.json').read_text()
)['changes']


# Saved fits from before a result named its points and weights (ADR-0152).
FITS_WITHOUT_IDENTITY = ('tests/fixtures/fit_tables/one', 'tests/fixtures/fit_tables/five')


def fit_figures(text):
    """The factors a fit result holds, for the whole fit and for each experiment."""
    block = gemmi.cif.read_string('data_fit\n' + text).sole_block()
    names = ('prof_r_factor', 'prof_wr_factor', 'prof_wr_expected', 'prof_cr_factor')
    names = (*names, 'prof_cwr_factor')
    figures = {
        name: block.find_value('_fit_result.' + name) for name in ('reduced_chi_square', *names)
    }
    columns = ('n_data_points', 'chi_square', *names)
    for row in block.find('_fit_result_bank.', ['experiment_id', *columns]):
        figures |= {f'{row[0]}.{name}': row[i] for i, name in enumerate(columns, 1)}
    return figures


def check_kept_figures(source, saved):
    given = fit_figures(source)
    assert None not in given.values() and len(given) > 6, 'The input states every figure'
    assert {name: Decimal(value) for name, value in fit_figures(saved).items()} == {
        name: six_digits(Decimal(value)) for name, value in given.items()
    }, 'A fit that does not name its points keeps the figures of the input file'
    assert 'points_digest' not in saved and 'dataset_weight' not in saved, (
        'Save does not invent which points an older fit had'
    )


def _pin_fitted_line(content, prefix, expected):
    def numbers(token):
        parsed = re.fullmatch(
            rb'([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)(?:\((\d+)\))?', token
        )
        assert parsed is not None, 'Fitted output is a finite numeric value with an optional s.u.'
        value = Decimal(parsed[1].decode())
        if parsed[2] is None:
            return (float(value),)
        uncertainty = Decimal(parsed[2].decode()).scaleb(value.as_tuple().exponent)
        return float(value), float(uncertainty)

    def restore(match):
        tokens = re.findall(rb'\S+', match[1])
        assert len(tokens) == len(expected), 'Fitted output retains every pinned numeric column'
        for token, pin in zip(tokens, expected, strict=True):
            assert numbers(token) == pytest.approx(numbers(pin), rel=5e-9, abs=5e-10), (
                'Fitted values and s.u. match the main regression pin at ADR-0057 precision: '
                + prefix.decode()
            )
        pins = iter(expected)
        return prefix + re.sub(rb'\S+', lambda _: next(pins), match[1])

    restored, count = re.subn(rb'(?m)^' + re.escape(prefix) + rb'([^\r\n]+)$', restore, content)
    assert count == 1, 'Each pinned fitted output row occurs exactly once: ' + prefix.decode()
    return restored


@pytest.mark.parametrize('case', tuple(REFERENCE['projects']))
@pytest.mark.parametrize('rule', ['iucr_19', 'iucr_99'])
def test_main_saved_bytes_regression_pin(tmp_path, case, rule):
    transitioned = dict(ORIGINAL['projects'][case][rule])
    for change in TRANSITIONS:
        if (change['case'], change['rule']) == (case, rule):
            assert transitioned.get(change['path']) == change['before'], (
                'Each byte transition binds the exact preceding immutable regression hash'
            )
            transitioned[change['path']] = change['after']
    assert transitioned == REFERENCE['projects'][case][rule], (
        'The complete ordered transition chain must reach exactly the current saved-byte pins'
    )
    api = importlib.import_module(API)
    project_source = ROOT / fixed_source_path(case)
    if case == 'tests/fixtures/e04_t1/reference/unused-free':
        with warnings.catch_warnings(record=True) as notes:
            warnings.simplefilter('always')
            project = api.Project.load(staged(project_source, tmp_path / 'input', rule))
        assert (
            sum(
                'unfittable_free_ignored' in str(note.message)
                and 'broad_lorentz_gamma_1' in str(note.message)
                and "this fit's data cannot determine it" in str(note.message)
                for note in notes
            )
            == 1
        ), 'The unused free input emits exactly one coded not-measured note'
        project.save_as(tmp_path / 'saved')
        actual = fingerprints(
            tmp_path / 'saved',
            order_reference=REFERENCE['projects'][case][rule],
            source=project_source,
        )
        saved = native_edi_bytes((tmp_path / 'saved/experiments/dream.edi').read_bytes())
        fixed = b'_instrument_profile.broad_lorentz_gamma_1 0.1\n'
        assert saved.count(fixed) == 1, (
            'The saved unsupported Lorentzian coefficient has exactly one fixed spelling'
        )
        # Reconstruct the frozen experiment format after checking the actual saved flag.
        restored = profile_schema_five(
            saved.replace(fixed, b'_instrument_profile.broad_lorentz_gamma_1 0.1()\n')
        )
        source = (project_source / 'experiments/dream.edi').read_bytes().splitlines()
        assert (
            b'_edi.schema_version 3' in source and restored.count(b'_edi.schema_version 5\n') == 1
        ), 'The regression compares a schema-six save to the exact schema-three experiment pin'
        assert b'_microstructure.' not in saved, (
            'The archived zero size and strain do not materialize active phase width rows'
        )
        for law, suffix in (('gauss', 'sigma_2'), ('lorentz', 'gamma_2')):
            prefix = f'_peak.broad_{law}_'.encode()
            fields = [prefix + kind + b' 0' for kind in (b'size', b'strain')]
            assert all(field in source for field in fields), (
                'Each restored historical width is an independently frozen fixed zero'
            )
            pattern = rb'(?m)^' + prefix + suffix.encode() + rb' [^\n]+\n'
            restored, count = re.subn(pattern, rb'\g<0>' + b'\n'.join(fields) + b'\n', restored)
            assert count == 1, 'The archived zero-width pair follows one saved profile anchor'
        if (
            actual['experiments/dream.edi']
            != REFERENCE['projects'][case][rule]['experiments/dream.edi']
        ):
            actual['experiments/dream.edi'] = prior_digest(
                restore_frozen_spelling(
                    restored.replace(b'_edi.schema_version 5\n', b'_edi.schema_version 3\n', 1),
                    (project_source / 'experiments/dream.edi').read_bytes(),
                ),
                REFERENCE['projects'][case][rule]['experiments/dream.edi'],
                name='experiments/dream.edi',
            )
    else:
        actual = snapshot(
            api, project_source, tmp_path, rule, order_reference=REFERENCE['projects'][case][rule]
        )
    if case == SILICON or case in PRASEODYMIUM:
        name = 'structures/si.edi' if case == SILICON else 'structures/structure.edi'
        representative = restore_representative((tmp_path / 'saved' / name).read_bytes(), case)
        if actual[name] != REFERENCE['projects'][case][rule][name]:
            actual[name] = prior_digest(
                representative,
                REFERENCE['projects'][case][rule][name],
                name=name,
            )
    if case == 'tests/fixtures/table_display':
        # The archived receipt covers the earlier attachment. Save copies the
        # current input attachment byte for byte even if its script has changed.
        assert transitioned['metadata_bytes.py'] == (
            '9afdb46a130cf835eaed3d3b143b81536ee8d58e36b70e2bb93893570d6622cb'
        ), 'Both uncertainty rules retain the original attached helper digest'
        assert (tmp_path / 'saved/metadata_bytes.py').read_bytes() == (
            project_source / 'metadata_bytes.py'
        ).read_bytes(), 'Save must copy the complete committed metadata helper verbatim'
        actual['metadata_bytes.py'] = transitioned['metadata_bytes.py']
        # The drawing helper reads the text of a missing uncertainty from the app since then.
        assert transitioned['run_functions.cjs'] == (
            '98901251c495b44bcd6449c6bdb3d76ac3c434b75b82d86b37aea3cd4afcbbf0'
        ), 'Both uncertainty rules retain the original attached drawing helper digest'
        assert actual['run_functions.cjs'] == (
            '7658ab350eec225dc4789bd1e1eb566697a6023b2f9529b806b3e25d235dee42'
        ), 'Save must copy the complete committed drawing helper verbatim'
        actual['run_functions.cjs'] = transitioned['run_functions.cjs']
    if case in FITS_WITHOUT_IDENTITY:
        check_kept_figures(
            (project_source / 'analysis/analysis.edi').read_text(),
            (tmp_path / 'saved/analysis/analysis.edi').read_text(),
        )
    for saved in (tmp_path / 'saved/experiments').glob('*.edi'):
        source = project_source / 'experiments' / saved.name
        check_source_spelling(saved.read_bytes(), source.read_bytes())
    check_project_spacing(tmp_path / 'saved')
    assert actual == REFERENCE['projects'][case][rule], (
        'The rounded-save regression preserves every saved path and byte under both s.u. rules; '
        'only independently checked orbit representatives, immutable-hash category movement, '
        'clocks, the checked free flag and the checked omitted title are normalized: '
        + case
        + ' / '
        + rule
    )


def test_project_round_trip_keeps_every_structure_view_field(tmp_path):
    api = importlib.import_module(API)
    source = ROOT / 'tests/fixtures/fittability/projects/cubic'
    input_project = staged(source, tmp_path / 'input', 'iucr_19')
    # This order is present in scan projects from earlier writers.
    legacy = {
        'show_labels': 'false',
        'show_moments': 'false',
        'range_a_min': '-0.125',
        'range_a_max': '1.250',
        'range_b_min': '-0.375',
        'range_b_max': '1.500',
        'range_c_min': '-0.625',
        'range_c_max': '1.750',
    }
    expected = legacy | {
        'atom_view': 'covalent',
        'colour_scheme': 'jmol',
        'atom_scale': '0.750',
        'adp_probability': '0.95',
        'labels': 'true',
        'atoms': 'all',
        'bonds': 'true',
        'cell': 'false',
        'axes': 'false',
        'moment_form': 'spherical',
        'moment_scale': '1.375',
        'moment_view': 'through_atom',
        'polyhedra': 'true',
        'polyhedra_colour': 'grey',
        'polyhedra_opacity': '0.37',
        'polyhedra_extent': 'complete',
        'polyhedra_centres': 'Fe',
        'polyhedra_corners': 'O',
        'polyhedra_max_distance': '2.73',
    }
    record = input_project / 'project.edi'
    record.write_text(
        record.read_text()
        + '\n'
        + ''.join(f'_structure_view.{key} {value}\n' for key, value in expected.items()),
        encoding='utf-8',
    )
    for name in ('saved', 'reloaded'):
        destination = tmp_path / name
        api.Project.load(input_project).save_as(destination)
        actual = re.findall(
            r'(?m)^_structure_view\.([a-z_]+)[ \t]+([^\r\n]+)$',
            (destination / 'project.edi').read_text(encoding='utf-8'),
        )
        assert dict(actual) == expected, (
            'Each save preserves every declared and legacy structure view value: ' + name
        )
        assert len(actual) == len(expected), (
            'Every structure view field is written exactly once after loading the project'
        )
        assert [key for key, _ in actual if key in legacy] == list(legacy), (
            'The legacy scan view keeps moment visibility between the labels and axis ranges'
        )
        input_project = destination


@pytest.mark.parametrize('case', tuple(REFERENCE['fit_projects']))
@pytest.mark.parametrize('rule', ['iucr_19', 'iucr_99'])
def test_main_fitted_descriptor_bytes_regression_pin(tmp_path, case, rule):
    observed = {}
    actual = fit_snapshot(
        importlib.import_module(API),
        corpus_case_dir('single-crystal-page-cwl-tbti-isotropic-extinction') / 'project',
        tmp_path,
        rule,
        order_reference=REFERENCE['fit_projects'][case][rule],
        observed=observed,
    )
    check_project_spacing(tmp_path / 'saved')

    def pinned(relative, prefix):
        matches = [
            line[len(prefix) :].split()
            for line in REFERENCE['fitted_tokens'][rule][relative]
            if line.startswith(prefix)
        ]
        assert len(matches) == 1, 'The frozen main save contains exactly one fitted numeric row'
        return [token.encode() for token in matches[0]]

    analysis = historical_solver_record(
        # The fit of the one experiment states its scope, an item newer than the pin (ADR-0154).
        fit_scope.without_scope(
            historical_fit_membership(
                # So do the points and the weight of the fit (ADR-0152).
                fit_identity.without_identity(
                    native_edi_bytes((tmp_path / 'saved/analysis/analysis.edi').read_bytes()),
                    {'experiment': 1.0},
                ),
                fitted_ids=FITTED_NAMES,
            ),
            'single',
        ),
        observed,
    )
    for name in (
        'reduced_chi_square',
        'objective_value',
        'prof_r_factor',
        'prof_wr_factor',
        'prof_wr_expected',
        'prof_cr_factor',
        'prof_cwr_factor',
    ):
        prefix = '_fit_result.' + name + ' '
        analysis = _pin_fitted_line(
            analysis, prefix.encode(), pinned('analysis/analysis.edi', prefix)
        )
    for prefix in (
        'experiment 220 ',
        (
            '1 deterministic experiment.linked_structure.structure.scale '
            'experiment.extinction.domain_radius '
        ),
    ):
        analysis = _pin_fitted_line(
            analysis, prefix.encode(), pinned('analysis/analysis.edi', prefix)
        )
    analysis = re.sub(rb'(?m)^(_fit_result.fitting_time[ \t]+)[^\r\n]+', rb'\1<CLOCK>', analysis)
    actual['analysis/analysis.edi'] = prior_digest(
        analysis,
        REFERENCE['fit_projects'][case][rule]['analysis/analysis.edi'],
        name='analysis/analysis.edi',
    )
    experiment = native_edi_bytes((tmp_path / 'saved/experiments/experiment.edi').read_bytes())
    for prefix in ('_extinction.domain_radius ', '_extinction.crystal_radius ', 'structure '):
        experiment = _pin_fitted_line(
            experiment, prefix.encode(), pinned('experiments/experiment.edi', prefix)
        )
    # Repeating this same fit with only the old mosaic spread (101811)
    # recovers every frozen calculated reflection byte under both s.u. rules.
    transitions = {
        'iucr_19': {b'98': (b'2037.57', b'2037.58')},
        'iucr_99': {
            b'50': (b'711.221', b'711.222'),
            b'132': (b'382.573', b'382.574'),
            b'216': (b'2492.03', b'2492.04'),
        },
    }
    source = corpus_case_dir('single-crystal-page-cwl-tbti-isotropic-extinction') / 'project'
    given = re.findall(
        rb'(?m)^_extinction\.mosaic_spread[ \t]+(\S+)$',
        (source / 'experiments/experiment.edi').read_bytes(),
    )
    assert given == [b'101810.87303300256'], 'The fixed mosaic spread comes from the input'
    prefix = b'_extinction.mosaic_spread '
    assert experiment.count(prefix + given[0] + b'\n') == 1, (
        'The fitted experiment retains the exact fixed mosaic spread'
    )
    previous = format(six_digits(Decimal(given[0].decode())), 'f').encode()
    experiment = experiment.replace(prefix + given[0] + b'\n', prefix + previous + b'\n')
    experiment = restore_calculated_reflections(
        experiment, reference_experiment(rule), transitions=transitions[rule]
    )
    experiment = restore_frozen_spelling(
        experiment, (source / 'experiments/experiment.edi').read_bytes()
    )
    actual['experiments/experiment.edi'] = prior_digest(
        experiment,
        REFERENCE['fit_projects'][case][rule]['experiments/experiment.edi'],
        name='experiments/experiment.edi',
        historical_profile=True,
    )
    for name, key in (('results.csv', 'point'), ('results_experiments.csv', 'experiment')):
        relative = 'analysis/' + name
        assert relative in actual, 'Every completed ordinary fit saves both result files'
        with (tmp_path / 'saved' / relative).open(newline='') as source:
            rows = list(csv.DictReader(source))
        assert len(rows) == 1 and rows[0]['point'] == 'fit' and rows[0][key], (
            'A single-experiment fit record describes precisely one completed fit'
        )
        assert None not in rows[0], 'The record contains exactly the declared CSV columns'
        actual.pop(relative)
    assert actual == REFERENCE['fit_projects'][case][rule], (
        'The fitted crystal-radius regression preserves every saved path and non-fitted byte '
        'under both s.u. rules, with checked fitted numbers, clocks and hash-verified '
        'category movement, description spelling and the checked omitted title; '
        'canonical experiment zlib/base64: '
        + (
            base64.b64encode(zlib.compress(experiment)).decode()
            if actual != REFERENCE['fit_projects'][case][rule]
            else ''
        )
    )
