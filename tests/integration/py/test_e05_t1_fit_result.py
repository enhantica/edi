"""gate 8: persisted LSQ names from diffraction-lib, numbers from CLI.

Independent authoring sources: diffraction-lib develop fit_result/base.py and lsq.py;
its analysis.py defines objective chi_square and degrees of freedom n_data-n_free.
No production fit-result projection supplies these expectations.
"""

from __future__ import annotations

import json
import re
import runpy
import shlex
import shutil
import sys
from operator import itemgetter
from pathlib import Path

import edi
import pytest
import yaml

from tests.fixtures import experiment_blocks
from tests.fixtures.e05_t1 import declarations, generate_joint_scan, wish_save
from tests.fixtures.example_catalogue.current_selection import (
    NEW_PROJECTS,
    SUCROSE_PAWLEY,
    WISH_MODE_FIT,
)
from tests.fixtures.metadata_transition.source_bytes import read_previous
from tests.fixtures.online_links.hdf5 import archive_members, committed_project_source
from tests.fixtures.project_save import fit_scope
from tests.fixtures.project_save.agreement import rounded_model_reference
from tests.fixtures.project_save.reference import (
    declared_rule,
    require_saved_parameters,
    saved_parameters,
    six_digits,
)
from tests.fixtures.project_save.rounded_input import materialize as rounded_input
from tools.testing.project_fixtures import fixed_source_path

ROOT = Path(__file__).resolve().parents[3]
CASES = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']
WISH_LEGACY_CASES = [case for case in CASES if case['id'] == WISH_MODE_FIT]
OTHER_LEGACY_CASES = [case for case in CASES if case['id'] not in {WISH_MODE_FIT, *NEW_PROJECTS}]
# This ADR-0130 transport case uses the ordinary model's persisted fit witness.
ARCHIVE_FIT_WITNESSES = {'pd-neut-cwl_lbco-hrpt_h5': 'pd-neut-cwl_lbco-hrpt'}
# Two patterns fitted each on its own (ADR-0048), and so is its record.
INDEPENDENT_FIT = 'pd-xray-cwl_ceo2-round-robin'
# Independent diffraction-lib selection, including fixed parameters and active profiles.
MODEL_COUNTS = {
    row['id']: row['n_parameters']
    for row in json.loads((ROOT / 'tests/fixtures/e05_t1/model_counts.json').read_text())['cases']
}


def scalars(text, prefix='_fit_result.'):
    output = {}
    for line in text.splitlines():
        tokens = shlex.split(line, comments=True)
        if len(tokens) == 2 and tokens[0].startswith(prefix):
            assert tokens[0] not in output, ' gate 8 persisted fit-result tags are unique'
            output[tokens[0]] = tokens[1]
    return output


def declared_background(case):
    # The authored project declaration owns identity, independently of its producer.
    project = ROOT / fixed_source_path(case['path'])
    models = set()
    for experiment in experiment_blocks.source_files(project):
        if experiment.parent != project / 'experiments' or experiment.suffix != '.edi':
            continue
        tags = [
            shlex.split(line)[1]
            for line in experiment_blocks.read_source(experiment).decode().splitlines()
            if line.startswith('_background.type ')
        ]
        models.add(tags[0] if tags else 'line-segment')
    assert models, ' gate 8 every codec witness must declare its background models'
    return ' + '.join(sorted(models))


def projection(case):
    record = case['record']
    n = int(record['n_points_fitted'])
    free = int(record['n_free'])
    return {
        'success': record['converged'],
        'message': record['status'],
        'iterations': record['iterations'],
        'fitting_time': '123.375',  # Synthetic codec seam; a fit's duration is not a golden.
        'reduced_chi_square': record['reduced_chi_square'],
        'result_kind': 'deterministic',
        'objective_name': 'chi_square',
        'objective_value': str(float(record['reduced_chi_square']) * max(n - free, 0)),
        'n_data_points': str(n),
        'n_parameters': str(MODEL_COUNTS[case['id']]),
        'n_free_parameters': str(free),
        'degrees_of_freedom': str(max(n - free, 0)),
        'covariance_available': 'true',
        'exit_reason': record['status'],
        'prof_wr_factor': record['rwp'],
        'profile_function': 'cwl_tch_pseudo_voigt_fcj',
        'background_function': declared_background(case),
    }


def test_cli_fixture_inventory():
    cli = ROOT / 'tests/fixtures/projects'
    registry = yaml.safe_load((cli / 'projects.yml').read_text())['projects']
    synthetic = 'pd-neut-cwl_nio-d20_synthetic'
    [synthetic_row] = [row for row in registry if row['id'] == synthetic]
    assert synthetic_row['title'] == 'NiO, simulated pattern', (
        'The Type IV witness uses a simulated pattern with counting noise'
    )
    sources = {row['id']: committed_project_source(cli / row['id']) for row in registry}
    archives = {name for name, source in sources.items() if source.is_file()}
    assert archives == set(ARCHIVE_FIT_WITNESSES), (
        ' gate 1 every registered NeXus project must name its persisted fit witness'
    )
    # Inventory admission follows declared inputs, independently of the loader under test.
    modes = {
        name: scalars((source / 'analysis/analysis.edi').read_text(), '_fitting_mode.').get(
            '_fitting_mode.type', 'single'
        )
        for name, source in sources.items()
        if name not in archives
    }
    assert modes[INDEPENDENT_FIT] == 'independent', (
        'The joined CeO2 example fits its standard and its sample each on its own'
    )
    expected = {
        name
        for name, source in sources.items()
        if name != synthetic
        and name not in archives
        and (modes[name] in {'single', 'joint'} or name == INDEPENDENT_FIT)
        and scalars(read_previous(source / 'project.edi').decode(), '_metadata.').get(
            '_metadata.purpose'
        )
        != 'simulation'
        and declarations.has_measured_data(source)
    }
    # A Joint scan reports one CSV result per input pattern, unlike the ordinary
    # fits below which exercise the project's single persisted fit category.
    scans = {
        name
        for name in expected
        if '_sequential_fit.data_dir ' in (sources[name] / 'analysis/analysis.edi').read_text()
    }
    witness = json.loads(generate_joint_scan.OUTPUT.read_text())
    assert scans == {witness['id']}, (
        'Every measured Joint scan in the CLI registry has its own point-record witness'
    )
    assert witness == generate_joint_scan.declaration(
        ROOT / fixed_source_path(witness['project'])
    ), 'The Joint scan fixture authenticates every declared input byte and its measured points'
    assert len(witness['points']) == len(set(witness['points'])) == 213, (
        'The registered CoSiO scan must retain all 213 independent pattern identities'
    )
    expected -= scans
    for archive, witness in ARCHIVE_FIT_WITNESSES.items():
        assert witness in expected, ' gate 1 each archive must name an admitted fitted folder'
        folder = sources[witness]
        assert archive_members(sources[archive]) == sorted(
            path.relative_to(folder).as_posix() for path in folder.rglob('*') if path.is_file()
        ), ' gate 1 the NeXus project must carry the complete fitted folder inventory'
        archived_fit = json.loads((cli / archive / 'expected.json').read_text())['quantities']
        folder_fit = json.loads((cli / witness / 'expected.json').read_text())['quantities']
        assert archived_fit == folder_fit, (
            ' gate 1 the NeXus case must retain the fitted folder references and regression pins'
        )
    assert len(CASES) == len(expected) and {row['id'] for row in CASES} == expected, (
        ' gate 1 every registered measured single and joint project and the joined CeO2 example '
        'have exactly one CLI fixture; '
        f'missing={sorted(expected - {row["id"] for row in CASES})}'
    )
    for row in CASES:
        record = ROOT / 'tests/fixtures/e05_t1' / (row['id'] + '.record')
        assert record.is_file(), (
            ' gate 1 every CLI fixture must retain its complete machine record'
        )
        assert (
            dict(line.split('=', 1) for line in record.read_text().splitlines()) == row['record']
        ), ' gate 1 the complete CLI record must match its frozen manifest witness'
    assert set(MODEL_COUNTS) == expected, (
        ' gate 8 every CLI fixture has an independent selected-model count'
    )
    assert all(MODEL_COUNTS[row['id']] > int(row['record']['n_free']) for row in CASES), (
        ' gate 8 selected-model counts include fixed parameters as well as fitted ones'
    )
    assert MODEL_COUNTS['pd-neut-cwl_lbco-hrpt_start-2'] < len(
        next(row for row in CASES if row['id'] == 'pd-neut-cwl_lbco-hrpt_start-2')['parameters']
    ), ' gate 8 inactive profile fields cannot inflate the CW selected-model count'
    native_ids = re.findall(
        r'^\{("[^"\n]+"),', (ROOT / 'tests/fixtures/e05_t1/cli.hpp').read_text(), re.MULTILINE
    )
    native_ids = [json.loads(token) for token in native_ids]
    assert len(native_ids) == len(expected) and set(native_ids) == expected, (
        ' gate 1 the actual-app native inventory contains every registered CLI project '
        'exactly once, including each newly registered background-model example'
    )
    assert {row['id']: row['mode'] for row in CASES} == {name: modes[name] for name in expected}, (
        ' gate 1 every CLI fixture was fitted in the mode its project declares'
    )
    assert {row['mode'] for row in CASES} == {'single', 'joint', 'independent'}, (
        ' gate 1 fixture inventory exercises every fitting mode without a scan'
    )


def codec_copy(case, target):
    source = ROOT / fixed_source_path(case['path'])
    packed = experiment_blocks.packed_experiment(source)
    shutil.copytree(source, target)

    # Retain a small real measured table and the complete model. Carried-result
    # sources recalculate it on Save; codec-only metadata retains its historical provenance.
    def short_pattern(data):
        lines = data.decode().splitlines()
        first = next(i for i, line in enumerate(lines) if line.startswith(('_data.', '_refln.')))
        while first < len(lines) and (not lines[first].strip() or lines[first].startswith('_')):
            first += 1
        header_end = first
        if case['id'] == 'pd-neut-cwl_yap-spodi_3k':
            # Keep the first measured triplet of SPODI, past the leading padding.
            while float(lines[first].split()[-1]) == 0:
                first += 1
        return '\n'.join(lines[:header_end] + lines[first : first + 3]) + '\n'

    for experiment in (target / 'experiments').glob('*.edi'):
        data = experiment.read_bytes()
        blocks = (
            experiment_blocks.unpack(data).values()
            if packed is not None and experiment.name == packed.name
            else (data,)
        )
        experiment.write_text('\n'.join(short_pattern(block) for block in blocks))
    return target


def carried_codec_reference(source, control_path, case, reference):
    if any(
        '_data.intensity_calc' in path.read_text()
        for path in (source / 'experiments').glob('*.edi')
    ):
        # This is an independent rounded input control, never an engine-produced
        # expected parameter set or a second Save through the same path.
        control = rounded_input(source, control_path)
        derived = rounded_model_reference(edi, control, case['record'])
        points, free = int(derived['n_points_fitted']), int(reference['n_free_parameters'])
        if points == 0:
            # An empty assessment preserves the imported record, including absent
            # factors; its historical fit count is not this truncated data's count.
            return reference
        reference |= {
            'n_data_points': str(points),
            'degrees_of_freedom': str(max(points - free, 0)),
            'reduced_chi_square': str(derived['reduced_chi_square']),
            'objective_value': str(derived['chi_square']),
            **{
                field: str(derived[metric])
                for field, metric in (
                    ('prof_r_factor', 'rp'),
                    ('prof_wr_factor', 'rwp'),
                    ('prof_wr_expected', 'rexp'),
                    ('prof_cr_factor', 'crp'),
                    ('prof_cwr_factor', 'cwrp'),
                )
            },
        }
    return reference


@pytest.mark.parametrize('case', CASES, ids=itemgetter('id'))
def test_persisted_cli_projection_survives_load_and_save(case, tmp_path):
    source = tmp_path / 'source'
    # A small model keeps the scalar record roundtrip independent of the mode solve.
    codec_inputs = {
        WISH_MODE_FIT: 'pd-neut-tof_ncaf-wish-3bank_start-5',
        **dict.fromkeys(NEW_PROJECTS, 'pd-neut-cwl_cosio-d20_start-1'),
    }
    codec_id = codec_inputs.get(case['id'], case['id'])
    codec_case = next(row for row in CASES if row['id'] == codec_id)
    codec_copy(codec_case, source)
    analysis = source / 'analysis/analysis.edi'
    reference = projection(case)
    if case['id'] == INDEPENDENT_FIT:
        # Before scope was stored, an independent fit identified itself by reporting each
        # pattern's own reduced chi-square. A generic termination message means a joint fit.
        reference['message'] = (
            'standard: converged, reduced chi-square 1; sample: converged, reduced chi-square 2'
        )
    analysis.write_text(
        analysis.read_text()
        + '\n'
        + ''.join(f'_fit_result.{key} {shlex.quote(value)}\n' for key, value in reference.items())
    )
    project = edi.Project.load(source)
    saved = tmp_path / 'saved'
    project.save_as(saved)
    actual = scalars((saved / 'analysis/analysis.edi').read_text())
    reference = carried_codec_reference(source, tmp_path / 'rounded-control', case, reference)
    # The input's record is older than the scope; the save writes the one ADR-0154 gives it.
    assert 'scope' not in reference, 'The input states no scope of its own'
    reference |= {'scope': fit_scope.recorded(source)}
    assert set(actual) == {'_fit_result.' + key for key in reference}, (
        ' gate 8 load/save retains supported diffraction-lib result fields '
        'and omits unavailable metrics'
    )
    numeric = {
        'iterations',
        'fitting_time',
        'reduced_chi_square',
        'objective_value',
        'n_data_points',
        'n_parameters',
        'n_free_parameters',
        'degrees_of_freedom',
        'prof_wr_factor',
        'prof_r_factor',
        'prof_wr_expected',
        'prof_cr_factor',
        'prof_cwr_factor',
    }
    for key, expected in reference.items():
        value = actual['_fit_result.' + key]
        if key in numeric:
            counts = {
                'iterations',
                'n_data_points',
                'n_parameters',
                'n_free_parameters',
                'degrees_of_freedom',
            }
            wanted = float(expected) if key in counts else six_digits(float(expected))
            assert float(value) == pytest.approx(wanted, rel=0, abs=0), (
                'Persisted counts stay exact and real fit metrics follow independent '
                'six-significant-digit rounding'
            )
        else:
            assert value == expected, (
                ' gate 8 result identity status and model-function strings survive reopening'
            )
    reopened = edi.Project.load(saved)
    again = tmp_path / 'again'
    reopened.save_as(again)
    assert scalars((again / 'analysis/analysis.edi').read_text()) == actual, (
        ' gate 8 repeated reopening preserves the last-fit category without drift'
    )


@pytest.mark.parametrize('case', OTHER_LEGACY_CASES, ids=itemgetter('id'))
def test_legacy_project_without_fit_result_keeps_model_state(case, tmp_path):
    check_legacy_save(case, tmp_path)


def check_legacy_save(case, tmp_path):
    source = codec_copy(case, tmp_path / 'source')
    project = edi.Project.load(source)
    expected = saved_parameters(project, declared_rule(source))
    target = tmp_path / 'saved'
    project.save_as(target)
    assert not scalars((target / 'analysis/analysis.edi').read_text()), (
        ' gate 8 saving a legacy project invents no fit result'
    )
    after = edi.Project.load(target)
    after_parameters = after.parameters
    assert len(after_parameters) == len(expected[0]['loaded']), (
        ' gate 8 legacy persistence retains every model parameter'
    )
    if case['id'] == WISH_MODE_FIT:
        wish_save.project_mode_parameters(expected, after, source, target, after_parameters)
    require_saved_parameters(after_parameters, expected, model=after, phase='loaded')
    require_saved_parameters(project.parameters, expected, model=project, phase='completed')


@pytest.mark.parametrize('status', ['done', 'cancelled', 'maxiter', 'nostep'])
def test_result_descent_provenance_survives_current_setting_change(status, tmp_path):
    case = next(row for row in CASES if row['id'] == 'pd-neut-cwl_lbco-hrpt_start-2')
    source = tmp_path / 'source'
    shutil.copytree(ROOT / fixed_source_path(case['path']), source)
    reference = projection(case)
    reference['descent'] = case['record']['descent']
    reference['exit_reason'] = reference['message'] = status
    reference['success'] = 'true' if status == 'done' else 'false'
    analysis = source / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text()
        + '\n'
        + ''.join(f'_fit_result.{key} {shlex.quote(value)}\n' for key, value in reference.items())
    )
    project = edi.Project.load(source)
    project.descent = 'fast_descent' if reference['descent'] != 'fast_descent' else 'ladder'
    saved = tmp_path / 'saved'
    project.save_as(saved)
    actual = scalars((saved / 'analysis/analysis.edi').read_text())
    assert actual.get('_fit_result.descent') == reference['descent'], (
        ' gate 8 producing CLI minimizer remains attached '
        'to completed and cancelled historical results'
    )
    assert actual['_fit_result.exit_reason'] == status, (
        ' gate 8 provenance retention preserves the terminal reason'
    )
    again = tmp_path / 'again'
    reopened = edi.Project.load(saved)
    assert str(reopened.descent) != reference['descent'], (
        ' gate 8 current minimizer is an independent changed-setting control'
    )
    reopened.save_as(again)
    assert scalars((again / 'analysis/analysis.edi').read_text()) == actual, (
        ' gate 8 repeated reopen never reconstructs historical descent from mutable settings'
    )


@pytest.mark.parametrize(
    'escape',
    [
        'cli-omission',
        'cli-duplicate',
        'count-omission',
        'native-omission',
        'record-omission',
        'record-change',
    ],
)
def test_registered_fit_inventory_refuses_missing_or_duplicate_witnesses(escape, monkeypatch):
    module = sys.modules[__name__]
    project_id = SUCROSE_PAWLEY
    test_cli_fixture_inventory()
    if escape == 'cli-omission':
        monkeypatch.setattr(module, 'CASES', [row for row in CASES if row['id'] != project_id])
    elif escape == 'cli-duplicate':
        monkeypatch.setattr(
            module, 'CASES', [*CASES, next(r for r in CASES if r['id'] == project_id)]
        )
    elif escape == 'count-omission':
        monkeypatch.setattr(
            module, 'MODEL_COUNTS', {k: v for k, v in MODEL_COUNTS.items() if k != project_id}
        )
    elif escape.startswith('record-'):
        record = ROOT / 'tests/fixtures/e05_t1' / (project_id + '.record')
        if escape == 'record-omission':
            original_is_file = Path.is_file
            monkeypatch.setattr(
                Path, 'is_file', lambda path: False if path == record else original_is_file(path)
            )
        else:
            original_read = Path.read_text
            monkeypatch.setattr(
                Path,
                'read_text',
                lambda path, *a, **kw: (
                    'mode=wrong\n' if path == record else original_read(path, *a, **kw)
                ),
            )
    else:
        original_read = Path.read_text
        header = ROOT / 'tests/fixtures/e05_t1/cli.hpp'

        def without_native_case(path, *args, **kwargs):
            content = original_read(path, *args, **kwargs)
            if path == header:
                content = '\n'.join(
                    line
                    for line in content.splitlines()
                    if not line.startswith('{"' + project_id + '"')
                )
            return content

        monkeypatch.setattr(Path, 'read_text', without_native_case)
    requirement = {
        'cli-omission': 'exactly one CLI fixture',
        'cli-duplicate': 'exactly one CLI fixture',
        'count-omission': 'independent selected-model count',
        'native-omission': 'actual-app native inventory',
        'record-omission': 'retain its complete machine record',
        'record-change': 'match its frozen manifest witness',
    }
    with pytest.raises(AssertionError, match=requirement[escape]):
        test_cli_fixture_inventory()


@pytest.mark.parametrize('stalled', [False, True], ids=['zero-gain', 'domain-stall'])
def test_zero_gain_converges_and_domain_blocked_positive_gain_stalls(stalled, tmp_path):
    materialize = runpy.run_path(str(ROOT / 'tests/fixtures/e05_t1/stop_projects.py'))[
        'materialize'
    ]
    source = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt_start-2/project'
    project = edi.Project.load(materialize(edi, source, tmp_path / 'source', stalled=stalled))
    outcome = project.analysis.fit()
    expected_status = edi.FitStatus.NO_STEP if stalled else edi.FitStatus.DONE
    assert outcome.status == expected_status, (
        'a zero-gain column must converge; a positive-gain column whose trials all leave '
        'the declared domain must remain a genuine stall'
    )
    assert outcome.converged == (not stalled), (
        'the predicted-gain distinction must agree with the public convergence flag'
    )
    if stalled:
        assert outcome.iterations == 1, (
            'the domain witness must reject every proposal in its first iteration'
        )
        assert outcome.reduced_chi_square == pytest.approx(1.5, rel=0.0, abs=1e-12), (
            'three residuals of one with one free parameter must retain chi-square over '
            'two degrees of freedom after the rejected descent'
        )
        assert project.structure.atom_sites[0].adp_iso.value == pytest.approx(
            0.0, rel=0.0, abs=0.0
        ), 'rejected negative proposals must preserve the declared zero driver'
    project.save_as(str(tmp_path / 'saved'))
    persisted = scalars((tmp_path / 'saved/analysis/analysis.edi').read_text())
    assert persisted.get('_fit_result.exit_reason') == ('no_step' if stalled else 'done'), (
        'saving a live stop result must preserve the actual terminal reason'
    )
    assert persisted.get('_fit_result.success') == ('false' if stalled else 'true'), (
        'saving a live stop result must preserve the predicted-gain success distinction'
    )


def test_valid_stop_fixture_still_refuses_a_missing_experiment_schema(tmp_path):
    materialize = runpy.run_path(str(ROOT / 'tests/fixtures/e05_t1/stop_projects.py'))[
        'materialize'
    ]
    source = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt_start-2/project'
    target = materialize(edi, source, tmp_path / 'source', stalled=True)
    assert edi.Project.load(str(target)) is not None, (
        'The genuine generated domain fixture must load before its missing-schema adversary'
    )
    experiment = target / 'experiments/hrpt.edi'
    lines = experiment.read_text().splitlines()
    declarations = [line for line in lines if line.split()[:1] == ['_edi.schema_version']]
    assert len(declarations) == 1, (
        'The actual normal writer supplies exactly one schema declaration'
    )
    experiment.write_text('\n'.join(line for line in lines if line not in declarations) + '\n')
    with pytest.raises(edi.IoError, match=r'_edi\.schema_version'):
        edi.Project.load(str(target))


def test_committed_nostep_witness_has_positive_gain_and_only_domain_rejections():
    cases = json.loads((ROOT / 'tests/fixtures/e05_t1/stops.json').read_text())['cases']
    case = next(row for row in cases if row['id'] == 'stop-nostep')
    record = case['record']
    assert record['status'] == 'no_step' and record['converged'] == 'false', (
        'the committed app witness must remain a genuine nonconverged stop'
    )
    assert int(record['iterations']) == 1 and int(record['n_free']) == 1, (
        'the app stall must retain one free driver and no accepted iteration'
    )
    assert int(record['terminal_unevaluable_trials']) > 0, (
        'the app stall must reject real out-of-domain proposals rather than a zero-gain column'
    )
    assert record['terminal_unevaluable_trials'] == record['unevaluable_trials'], (
        'every domain rejection must belong to the only executed iteration'
    )
    assert record['nonfinite_trials'] == '0', (
        'the authored stall must arise from its declared domain with finite arithmetic'
    )
    assert int(record['n_points_fitted']) == 3 and float(record['reduced_chi_square']) == 1.5, (
        'the app witness must retain the independently declared three unit residuals'
    )
    expected = case['closed_form']
    assert expected['predicted_gain'] == 3.0 and expected['chi_square'] == 3.0, (
        'the independently derived scalar gradient and normal matrix give positive gain three'
    )


def test_materialized_stop_keeps_actual_cwl_profile_and_refuses_its_removal(tmp_path):
    materialize = runpy.run_path(str(ROOT / 'tests/fixtures/e05_t1/stop_projects.py'))[
        'materialize'
    ]
    source = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt_start-2/project'
    target = materialize(edi, source, tmp_path / 'source', stalled=True)
    experiment = target / 'experiments/hrpt.edi'
    text = experiment.read_text()
    assert scalars(text, '_experiment_type.')['_experiment_type.beam_mode'] == (
        'constant wavelength'
    ), 'The independently declared original CWL beam is retained rather than retagged'
    assert scalars(text, '_peak_profile.')['_peak_profile.function'] == 'cwl_tch_pseudo_voigt', (
        'The actual saved profile must survive the synthetic background/data replacement'
    )
    assert edi.Project.load(str(target)) is not None, (
        'The complete real saved profile/calibration source loads before its typed adversary'
    )
    lines = text.splitlines()
    profile = [line for line in lines if line.split()[:1] == ['_peak_profile.function']]
    assert len(profile) == 1, 'The normal writer supplies one actual profile declaration'
    experiment.write_text('\n'.join(line for line in lines if line not in profile) + '\n')
    with pytest.raises(
        edi.DomainValidationError, match=r'_experiment_type\.beam_mode.*_peak_profile\.function'
    ):
        edi.Project.load(str(target))
