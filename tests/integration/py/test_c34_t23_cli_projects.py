#  adaptation: seed inputs/pins were byte-identical and three seeds non-executing.
#  additionally requires the seven declared imported minimizers to be crysta.
# Only those declarations, analysis settings, scan pins and validated excluded cells may change;
# all seeds execute. Other original blobs stay pinned; four exact re-taken pins are restored below.
"""CLI project plane: independent source identity and consumed-model semantics.

The source object inventory was measured from crysta origin/main, independently of edi.
Numerical fit outputs copied from crysta are REGRESSION PINS, not correctness references.
"""

from __future__ import annotations

import hashlib
import importlib.util
import json
import re
import shlex
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

import pytest
import yaml
from mkdocs.config import load_config

from tests.fixtures import experiment_blocks
from tests.fixtures.c06_t8.variant_name_projection import restore_variant_name
from tests.fixtures.c34_t23_cli_projects.retaken_pins import SEEDS as RETAKEN_SEEDS
from tests.fixtures.c34_t23_cli_projects.retaken_pins import retained_pin_bytes
from tests.fixtures.constraint_expressions.cosio_seed_bytes import legacy_seed
from tests.fixtures.constraint_expressions.ncaf_follower_bytes import historical_followers
from tests.fixtures.cwl_family.historical import original_tokens
from tests.fixtures.e09_t75_workflow import active, ci_jobs, ci_route, expression_value
from tests.fixtures.example_catalogue.retained_bytes import retained_bytes
from tests.fixtures.example_text import replaced
from tests.fixtures.excluded_display.historical_bytes import historical_excluded_bytes
from tests.fixtures.metadata_transition import (
    example_constraints,
    retired_source_fields,
    schema_six_inputs,
)
from tests.fixtures.online_links.hdf5 import committed_project_source
from tests.fixtures.table_display.metadata_bytes import pre_catalogue_bytes, restore
from tests.integration.py.ci_runner_contract import self_hosted_runners
from tests.integration.py.test_e04_t1_app_contract import (
    CADENCE_ROUTES,
    cadence_route,
    producer_runs,
)

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / 'docs/user/cli'
FIXED = ROOT / 'tests/fixtures/projects'
FIXTURES = ROOT / 'tests/fixtures/c34_t23_cli_projects'
SOURCE = json.loads((FIXTURES / 'source-objects.json').read_text())
IDS = json.loads((FIXTURES / 'project-ids.json').read_text())
PROJECT_IDS = IDS['source_to_project']


def content_id(raw):
    return hashlib.sha1(
        b'blob ' + str(len(raw)).encode() + b'\0' + raw, usedforsecurity=False
    ).hexdigest()


def blob_id(path, relative=None):
    raw = path.read_bytes()
    if relative is not None:
        raw = schema_six_inputs.previous_bytes(relative, raw)
    return content_id(original_tokens(raw))


def retained_seed_bytes(name, raw, expected):
    # Keep the imported blob pins; validate excluded cells before reversing their new spelling.
    if content_id(raw) == expected:
        return raw
    return historical_excluded_bytes(name.removeprefix('project/'), raw)


def require_estimate_cli_extension(path, name, live_directory):
    extension = json.loads(
        (ROOT / 'tests/fixtures/c13_t4_march/regression-pins.json').read_text()
    )['sha256']
    fixture = ROOT / 'tests/fixtures/background_estimate'
    baseline = fixture / (
        'cli-before.edi' if name.endswith('hrpt.edi') else 'cli-expected-before.json'
    )
    assert (
        hashlib.sha256(original_tokens(baseline.read_bytes())).hexdigest()
        == extension[(live_directory / name).relative_to(ROOT).as_posix()]
    ), 'The estimate extension must retain the independently pinned prior CLI witness'
    if name.endswith('hrpt.edi'):
        allowed = tuple(
            '_background_estimate.' + field + ' '
            for field in ('mode', 'method', 'width', 'smoothness', 'n_points', 'use_model')
        )
        retained = [
            line
            for line in original_tokens(path.read_bytes()).decode().splitlines()
            if line.strip() and not line.startswith(allowed)
        ]
        before = [
            line
            for line in original_tokens(baseline.read_bytes()).decode().splitlines()
            if line.strip()
        ]
        assert retained == before, (
            'The LBCO input may add six estimate settings while retaining other nonblank lines'
        )
        return
    assert path.read_bytes() == baseline.read_bytes(), (
        'The manual estimate category must preserve every byte of the existing fit regression pins'
    )


def checker():
    path = ROOT / 'tools/checks/cli_projects.py'
    assert path.is_file(), ' requires the executable CLI-project checker and real-loader seam'
    spec = importlib.util.spec_from_file_location('c34_edi_cli_projects', path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def registry():
    path = CLI / 'projects.yml'
    assert path.is_file(), ' requires a project registry with explicit executing membership'
    rows = yaml.safe_load(path.read_text())['projects']
    assert len({row['id'] for row in rows}) == len(rows), ' project ids must be unique'
    return rows


def restore_retaken_pin(project_id, name, path):
    if project_id not in RETAKEN_SEEDS or name != 'expected.json':
        return
    raw = path.read_bytes()
    retained = retained_pin_bytes(project_id, raw)
    for changed in (
        retained,
        raw + b' ',
        raw.replace(b'"regression-pin"', b'"reference"', 1),
        raw.replace(b'"tol_abs"', b'"unexpected_tolerance"', 1),
    ):
        with pytest.raises(AssertionError, match='every reviewed source byte'):
            retained_pin_bytes(project_id, changed)
    other = next(seed for seed in sorted(RETAKEN_SEEDS) if seed != project_id)
    with pytest.raises(AssertionError, match='every reviewed source byte'):
        retained_pin_bytes(other, raw)
    path.write_bytes(retained)


def restore_seed_pin(project_id, live_directory, path):
    assert path.is_file() and not path.is_symlink(), (
        'Expected regression pins must remain materialized regular files'
    )
    relative = (live_directory / 'expected.json').relative_to(ROOT)
    raw = path.read_bytes()
    retained = retained_bytes(relative, raw)
    projected = restore_variant_name(
        relative, experiment_blocks.historical_pin_bytes(relative, raw)
    )
    if retained != projected:
        # The catalogue replacement already restores the original seed, before main's retake.
        path.write_bytes(retained)
    else:
        path.write_bytes(projected)
        restore_retaken_pin(project_id, 'expected.json', path)


def _assert_live_stop_rules(live_directory):
    import edi  # noqa: PLC0415 - only the live model check requires the extension

    live_analysis = (live_directory / 'project/analysis/analysis.edi').read_text()
    assert not re.search(r'(?m)^_minimizer\.stop_rule\s', live_analysis), (
        'The current seed must use the canonical stop-rule set instead of the legacy scalar'
    )
    declared_sets = re.findall(r'(?m)^_minimizer\.stop_rules\s+([^\n]+)', live_analysis)
    assert len(declared_sets) <= 1, 'Each seed declares at most one unambiguous stop-rule set'
    if declared_sets:
        assert ' '.join(shlex.split(declared_sets[0])).split() == [
            'chi_square_change',
            'shift_su',
        ], 'An explicit retained default set must preserve both original effective stopping rules'
    assert (
        edi.Project.load(live_directory / 'project').analysis.stop_rules
        == 'chi_square_change shift_su'
    ), (
        'Stop rules: every live retained seed executes both effective rules, including an '
        'omitted default'
    )


def _assert_historical_stop_rule(live_directory, name):
    _assert_live_stop_rules(live_directory)
    declared = retired_source_fields.previous_live_bytes(
        (live_directory / name).relative_to(ROOT).as_posix(),
        (live_directory / name).read_bytes(),
    )
    assert [
        line.strip()
        for line in declared.decode().splitlines()
        if line.startswith('_minimizer.stop_rule ')
    ] == ['_minimizer.stop_rule shift_su'], (
        'Each retained seed declares the owner-selected Shift/s.u. rule exactly once'
    )


def restore_seed_tree(live_directory, destination):
    directory = restore(live_directory, destination)
    packed = experiment_blocks.packed_experiment(live_directory / 'project', root=ROOT)
    if packed is not None:
        retained = directory / packed.relative_to(live_directory)
        for bank in experiment_blocks.unpack(packed.read_bytes()):
            path = retained.with_name(bank + '.edi')
            assert not path.exists(), 'A packed bank may not shadow a separate seed input'
            path.write_bytes(pre_catalogue_bytes(packed.with_name(path.name)))
        retained.unlink()
    return directory


@pytest.mark.live_examples('The shipped records keep their reviewed bytes.')
@pytest.mark.parametrize('project_id', sorted(SOURCE['projects']))
def test_seed_regression_pin_tree_is_byte_identical_to_crysta_main(project_id, tmp_path):
    expected = SOURCE['projects'][project_id]
    live_directory = CLI / PROJECT_IDS[project_id]
    assert (live_directory / 'project').is_dir(), (
        'Every existing crysta fitting project must have a seed'
    )
    assert not (CLI / project_id).exists(), (
        ' renamed seeds must not leave obsolete kebab-only project directories'
    )
    directory = restore_seed_tree(live_directory, tmp_path / 'retained-seed')
    paths = {
        path.relative_to(directory).as_posix(): path
        for path in (directory / 'project').rglob('*')
        if path.is_file()
    }
    paths['expected.json'] = directory / 'expected.json'
    assert set(paths) == set(expected), (
        ' seed file inventory must equal the independent source tree'
    )
    restore_seed_pin(project_id, live_directory, paths['expected.json'])
    public_metadata = json.loads(
        (ROOT / 'tests/fixtures/e04_t12_public_release/project-metadata.json').read_text()
    )
    for name, path in paths.items():
        assert path.is_file() and not path.is_symlink(), (
            ' seed files must be materialized regular files'
        )
        adaptation = public_metadata.get((live_directory / name).relative_to(ROOT).as_posix())
        if adaptation and name != 'project/analysis/analysis.edi':
            assert adaptation['before_blob'] == expected[name], (
                'the metadata adaptation must retain its independently inventoried upstream blob'
            )
            assert (
                blob_id(path, (live_directory / name).relative_to(ROOT))
                == adaptation['after_blob']
            ), 'the public copy must equal the complete pinned metadata-only adaptation'
            continue
        if name == 'project/analysis/analysis.edi':
            originals = json.loads(
                (ROOT / 'tests/fixtures/c34_t24_minimizer/seed-analysis-before.json').read_text()
            )

            def retained_lines(text):
                return [
                    line.strip()
                    for line in text.splitlines()
                    if line.strip()
                    and not line.startswith((
                        '_minimizer.descent ',
                        '_minimizer.chi_square_tolerance ',
                        '_minimizer.stop_rule ',
                        '_minimizer.stop_rules ',
                    ))
                ]

            expected_lines = retained_lines(originals[project_id])
            if project_id in {
                'cosio-d20-s1',
                'cosio-d20-s4',
                'lbco-hrpt-s2',
                'lbco-hrpt-s4',
                'ncaf-wish-2bank-s3',
                'si-sepd-s2',
                'si-sepd-s5',
            }:
                expected_lines = [
                    '_minimizer.type crysta' if line.startswith('_minimizer.type ') else line
                    for line in expected_lines
                ]
            contents = example_constraints.previous_content(path.read_bytes())
            _assert_historical_stop_rule(live_directory, name)
            if project_id == 'cosio-d20-scan-3f':
                contents = legacy_seed('analysis/analysis.edi', contents)
            assert retained_lines(contents.decode()) == expected_lines, (
                ' seed adaptation changes only the seven declared minimizers to crysta; '
                ' descent/tolerance and the declared Shift/s.u. rule are the permitted additions'
            )
            continue
        if project_id == 'cosio-d20-scan-3f' and name == 'expected.json':
            original = ROOT / 'tests/fixtures/c34_t24_minimizer/scan-expected-before.json'
            assert json.loads(path.read_text()) != json.loads(original.read_text()), (
                ' scan-3f extend must change parsed expected values, not formatting'
            )
            continue
        if project_id == 'lbco-hrpt-s2' and name in {
            'expected.json',
            'project/experiments/hrpt.edi',
        }:
            require_estimate_cli_extension(path, name, live_directory)
            continue
        if project_id in {
            'cosio-d20-s1',
            'cosio-d20-s4',
            'ncaf-wish-2bank-s3',
            'si-sepd-s2',
            'si-sepd-s5',
        } and name.startswith('project/experiments/'):
            #  changes ONLY the calculator declaration. Reversing that exact
            # declaration restores the original independently inventoried blob identity.
            raw = original_tokens(path.read_bytes()).replace(
                b'_calculator.type crysta', b'_calculator.type cryspy'
            )
            raw = retained_seed_bytes(name, raw, expected[name])
            assert content_id(raw) == expected[name], (
                'Calculator and validated excluded-cell adaptations retain every other seed byte'
            )
            continue
        if (project_id, name) in {
            ('cosio-d20-scan-3f', 'project/structures/cosio.edi'),
            ('ncaf-wish-3bank-s5', 'project/structures/ncaf.edi'),
        }:
            filename = name.removeprefix('project/')
            transform = legacy_seed if project_id.startswith('cosio') else historical_followers
            raw = transform(filename, path.read_bytes())
            restored = hashlib.sha1(
                b'blob ' + str(len(raw)).encode() + b'\0' + raw, usedforsecurity=False
            ).hexdigest()
            assert restored == expected[name], (
                'only the declared Co Biso or NCAF follower flags may alter a seed structure'
            )
            continue
        raw = example_constraints.previous_content(path.read_bytes())
        raw = retained_seed_bytes(name, original_tokens(raw), expected[name])
        assert content_id(raw) == expected[name], (
            'Seed bytes retain source blob ids and regression-pin kinds after the validated '
            'excluded-cell convention reversal'
        )


def _mutated_pin_bytes(raw, defect):
    data = json.loads(raw)
    quantity = next(iter(next(iter(data['variants'].values()))['quantities'].values()))
    assert quantity['kind'] == 'regression-pin', (
        'The mutation control must reach an existing numerical regression pin'
    )
    field, replacement = {
        'value': ('value', quantity['value'] + 0.125),
        'kind': ('kind', 'reference'),
        'tolerance': ('tol_abs', 0.125),
    }[defect]
    quantity[field] = replacement
    return (json.dumps(data, indent=2) + '\n').encode()


def _check_original_retaken_barrier(project_id, defect):
    row = json.loads((FIXTURES / 'retaken-pins.json').read_text())['seeds'][project_id]
    after = row['after_text'].encode()
    assert retained_pin_bytes(project_id, after) == row['before_text'].encode(), (
        'The original retake control must first restore every authenticated historical byte'
    )
    with pytest.raises(
        AssertionError, match=r'^A re-taken pin must equal every reviewed source byte$'
    ):
        retained_pin_bytes(project_id, _mutated_pin_bytes(after, defect))


def _current_seed_rejection(project_id, defect):
    updates = json.loads((ROOT / 'tests/fixtures/c06_t8/seed-updates.json').read_text())['files']
    name = f'docs/user/cli/{PROJECT_IDS[project_id]}/expected.json'
    variants = json.loads(
        (ROOT / 'tests/fixtures/c06_t8/variant-name-projection.json').read_text()
    )['files']
    if defect in {'value', 'kind', 'tolerance'} and name in variants:
        return r'^The variant rename must first authenticate every current source byte$'
    if defect in {'value', 'kind', 'tolerance'} and name in updates:
        assert updates[name]['kind'] == 'regression-and-retired-strategy-update', (
            'The earlier seed barrier must be the exact declared regression transition'
        )
        return r'^A seed update first authenticates every current scientific and metadata byte$'
    return (
        r'pinned|blob ids|source tree|regular files|archived source|'
        r'reviewed source byte|exact committed'
    )


@pytest.mark.live_examples('The shipped records keep their reviewed bytes.')
@pytest.mark.parametrize('project_id', sorted(RETAKEN_SEEDS))
@pytest.mark.parametrize('defect', ['value', 'kind', 'tolerance', 'input', 'extra', 'missing'])
def test_retaken_seed_regression_pins_reject_byte_and_inventory_changes(
    project_id, defect, tmp_path, monkeypatch
):
    from tests.fixtures.table_display import metadata_bytes  # noqa: PLC0415

    directory = tmp_path / 'docs/user/cli' / PROJECT_IDS[project_id]
    shutil.copytree(CLI / PROJECT_IDS[project_id], directory)
    (tmp_path / 'tests').mkdir()
    (tmp_path / 'tests/fixtures').symlink_to(ROOT / 'tests/fixtures', target_is_directory=True)
    monkeypatch.setattr(sys.modules[__name__], 'ROOT', tmp_path)
    monkeypatch.setattr(sys.modules[__name__], 'CLI', directory.parent)
    monkeypatch.setattr(metadata_bytes, 'ROOT', tmp_path)
    test_seed_regression_pin_tree_is_byte_identical_to_crysta_main(
        project_id, tmp_path / 'positive'
    )
    expected_file = directory / 'expected.json'
    if defect in {'value', 'kind', 'tolerance'}:
        _check_original_retaken_barrier(project_id, defect)
        expected_file.write_bytes(_mutated_pin_bytes(expected_file.read_bytes(), defect))
    elif defect == 'input':
        path = directory / 'project/project.edi'
        path.write_bytes(path.read_bytes() + b'\n# unexpected project byte\n')
    elif defect == 'extra':
        (directory / 'project/extra.edi').write_text('unexpected extra input\n')
    else:
        expected_file.unlink()
    with pytest.raises(
        AssertionError,
        match=_current_seed_rejection(project_id, defect),
    ):
        test_seed_regression_pin_tree_is_byte_identical_to_crysta_main(
            project_id, tmp_path / 'negative'
        )


@pytest.mark.live_examples('The release registry names every shipped project and its page.')
def test_registry_executes_owner_declared_set_and_retains_every_seed():
    rows = registry()
    by_id = {row['id']: row['executing'] for row in rows}
    assert set(PROJECT_IDS) == set(SOURCE['projects']), (
        ' the owner rename table must cover every independent source case exactly'
    )
    assert len(set(PROJECT_IDS.values())) == len(PROJECT_IDS), (
        ' each independent source case must retain its own distinct destination id'
    )
    for project_id in set(PROJECT_IDS.values()) | {'pd-neut-tof_diamond-dream_basic'}:
        assert project_id in by_id, ' every seed and diamond must remain registered'
        assert by_id[project_id] is True, (
            ' all seeds, including the three formerly deferred tolerance pins, must execute'
        )
    assert all(isinstance(row.get('executing'), bool) for row in rows), (
        ' every registry project must explicitly declare executing membership'
    )
    assert all(
        re.fullmatch(r'[a-z0-9]+(?:-[a-z0-9]+)*(?:_[a-z0-9]+(?:-[a-z0-9]+)*){1,2}', row['id'])
        for row in rows
    ), ' every registered id needs two or three lowercase kebab parts separated by underscores'


def nav_paths(value):
    if isinstance(value, str):
        return {value}
    if isinstance(value, dict):
        return set().union(*(nav_paths(item) for item in value.values()))
    if isinstance(value, list):
        return set().union(*(nav_paths(item) for item in value))
    return set()


@pytest.mark.live_examples('The release registry names every shipped project and its page.')
def test_effective_docs_navigation_has_descriptive_project_pages():
    rows = registry()
    config = load_config(config_file=str(ROOT / 'mkdocs.yml'))
    config = config.plugins.on_config(config)
    paths = nav_paths(config['nav'])
    for row in rows:
        prefix = f'user/cli/{row["id"]}/'
        candidates = [ROOT / 'docs' / path for path in paths if path.startswith(prefix)]
        if not row.get('user-facing', False):
            assert not candidates, 'Retained fixture pages must leave the user navigation'
            committed_project_source(CLI / row['id'])
            continue
        assert candidates, 'Every user-facing case must appear in effective docs navigation'
        descriptions = []
        for path in candidates:
            assert path.is_file(), ' each project nav link must resolve to a page'
            descriptions.extend(
                line.strip()
                for line in path.read_text().splitlines()
                if line.strip() and not line.lstrip().startswith(('#', '`', '-', '|', '['))
            )
        assert any(len(line.split()) >= 5 for line in descriptions), (
            ' each nav page needs prose describing what its project fits and why'
        )


def task_commands(manifest, name, environment='default', seen=None):
    seen = set() if seen is None else seen
    identity = (environment, name)
    if identity in seen:
        return []
    seen.add(identity)
    environments = manifest.get('environments', {})
    # The default feature is implicit when no default environment is declared.
    # Named environments must still resolve explicitly; no fallback may hide one.
    if environment == 'default' and environment not in environments:
        features = []
    else:
        assert environment in environments, (
            'Task reachability requires a declared named environment: ' + environment
        )
        features = environments[environment]
    if isinstance(features, dict):
        tasks = {} if features.get('no-default-feature') else dict(manifest['tasks'])
        features = features['features']
    else:
        tasks = dict(manifest['tasks'])
    for feature in features:
        tasks.update(manifest['feature'][feature].get('tasks', {}))
    assert name in tasks, (
        'Task reachability requires the task in its effective environment: '
        + environment
        + '/'
        + name
    )
    task = tasks[name]
    if isinstance(task, str):
        return [task]
    command = task.get('cmd', '')
    result = [' '.join(command) if isinstance(command, list) else command]
    for dependency in task.get('depends-on', []):
        if isinstance(dependency, str):
            dep_name, dep_environment = dependency, environment
        else:
            assert set(dependency) <= {'task', 'environment'}, (
                ' dependency reachability must not silently ignore execution modifiers'
            )
            dep_name = dependency['task']
            dep_environment = dependency.get('environment', environment)
        result.extend(task_commands(manifest, dep_name, dep_environment, seen))
    return result


def test_pull_request_ci_and_verify_execute_the_complete_registry():
    # Independent task-graph controls retain implicit default, qualified edges,
    # explicit default features and named-environment isolation in the resolver.
    control = {
        'tasks': {
            'root-only': 'root command',
            'qualified': {'depends-on': [{'task': 'feature-only', 'environment': 'app'}]},
        },
        'environments': {'app': {'features': ['app'], 'no-default-feature': True}},
        'feature': {'app': {'tasks': {'feature-only': 'feature command'}}},
    }
    assert task_commands(control, 'root-only') == ['root command'], (
        'An omitted default environment must retain the root default-feature tasks'
    )
    assert list(filter(None, task_commands(control, 'qualified'))) == ['feature command'], (
        'An implicit default must follow an explicitly environment-qualified dependency'
    )
    with pytest.raises(AssertionError, match='declared named environment'):
        task_commands(control, 'root-only', environment='missing')
    with pytest.raises(AssertionError, match='effective environment'):
        task_commands(control, 'root-only', environment='app')
    control['environments']['default'] = {'features': ['app'], 'no-default-feature': True}
    assert task_commands(control, 'feature-only') == ['feature command'], (
        'An explicit isolated default must retain its declared feature tasks'
    )
    with pytest.raises(AssertionError, match='effective environment'):
        task_commands(control, 'root-only')
    control['environments']['default'] = ['app']
    assert task_commands(control, 'root-only') == ['root command'], (
        'An explicit feature-list default must continue to inherit the root tasks'
    )
    assert task_commands(control, 'feature-only') == ['feature command'], (
        'An explicit feature-list default must retain its declared feature tasks'
    )
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    assert_registry_wiring(
        manifest, yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())
    )


def cli_shard_count(job, step, event, platform, route, full):
    from tools.ci import ci_shard  # noqa: PLC0415 - inspect the actual shard selector

    cadence = expression_value(job['env']['CI_CADENCE'], event, **route)
    assert cadence == (('platform' if platform == 'macOS' else 'night') if full else 'pr'), (
        'The CLI shards use the actual full or fast matrix cadence'
    )
    route = {
        **route,
        'bindings': {**route['bindings'], 'runner.os': platform, 'env.APP_PLATFORM': platform},
    }
    return sum(
        1
        for row in ci_shard.plan(ci_shard.table(), platform, cadence)
        if active(
            step,
            event,
            outputs={
                ('build', 'outcome'): 'success',
                ('shard', 'cli_projects'): str('cli_projects' in row['units']).lower(),
            },
            **route,
        )
    )


def cli_job_runs(job, runners, jobs, event, route):
    if 'if' not in job:
        return True
    if job['if'] == '${{ !inputs.core_only }}' and all(row[0] == 'self-hosted' for row in runners):
        return True
    if job.get('environment') != 'crysta-source' or any(
        row[0] != 'github-hosted' for row in runners
    ):
        return False
    states = {'changes': 'success', 'core': 'success', 'crysta-sdk': 'success'}
    try:
        return active(job, event, states=states, **route) and all(
            not active(
                job,
                'pull_request',
                states=states,
                fork=True,
                core_only=repair,
                **ci_route(jobs, 'pull_request', 'main'),
            )
            for repair in (False, True)
        )
    except AssertionError:
        return False


def assert_registry_wiring(manifest, workflow, *, routes=None):
    runner = 'tools/checks/cli_projects.py'
    for name in ('verify', 'verify-quick', 'verify-full'):
        commands = task_commands(manifest, name)
        assert any(runner in command and '--project' not in command for command in commands), (
            ' verify must execute the entire CLI registry through its checking runner'
        )
    triggers = workflow.get('on', workflow.get(True, {}))
    assert 'pull_request' in triggers, ' CLI CI must run on pull requests'
    raw = workflow.get('jobs', {})
    if routes is None:
        cli_only = {
            'needs.changes.outputs.fast_cli': 'true',
            'needs.changes.outputs.fast_core': 'false',
        }
        core_only = {
            'needs.changes.outputs.fast_cli': 'false',
            'needs.changes.outputs.fast_core': 'true',
        }
        scenarios = [(cadence_route(raw, name, groups=cli_only), True) for name in CADENCE_ROUTES]
        scenarios.append((cadence_route(raw, 'task-pr', groups=core_only), False))
    else:
        scenarios = [((event, ci_route(raw, event, base), True), True) for event, base in routes]
    for (event, route, full), cli_selected in scenarios:
        platforms = registry_platforms(manifest, raw, event, route, full)
        fast = route['bindings'].get('needs.changes.outputs.mode') == 'fast'
        full_hosts = ['Linux', 'Windows'] if routes is None else ['Linux', 'Windows', 'macOS']
        expected = full_hosts if full else ['Linux'] if fast and cli_selected else []
        assert sorted(platforms) == expected, (
            'CI executes the full CLI registry exactly once per selected OS and skips '
            f'unselected Linux CLI work on {event}: observed {platforms}'
        )


def registry_platforms(manifest, raw, event, route, full):
    runner = 'tools/checks/cli_projects.py'
    platforms = []
    for key, job in ci_jobs(raw, event, route['base_ref']).items():
        if job.get('continue-on-error') or not job.get('steps'):
            continue
        runners = self_hosted_runners(job)
        if not cli_job_runs(job, runners, raw, event, route):
            continue
        for step in job['steps']:
            if step.get('continue-on-error'):
                continue
            invoked = re.fullmatch(
                r'\s*pixi run (?:--skip-deps )?([a-z][a-z0-9-]*)\s*', step.get('run', '')
            )
            if invoked and invoked[1] in manifest['tasks']:
                commands = task_commands(manifest, invoked[1])
                if not any(runner in item and '--project' not in item for item in commands):
                    continue
                if 'if' not in step:
                    platforms.extend(row[1] for row in runners)
                    continue
                if not key.startswith('test-'):
                    continue
                producer = key.replace('test-', 'build-', 1)
                if producer not in raw or not producer_runs(raw, producer, event, route):
                    continue
                for _, platform, _ in runners:
                    count = cli_shard_count(job, step, event, platform, route, full)
                    platforms.extend([platform] * count)
    return platforms


@pytest.fixture
def project_copy(tmp_path):
    source = FIXED / 'pd-neut-tof_si-sepd_start-2/project'
    assert source.is_dir(), ' the Si seed must exist for real-loader exercise'
    target = tmp_path / 'project'
    shutil.copytree(source, target)
    return target


def test_loaded_settings_reject_comment_and_ignored_metadata_tokens(project_copy):
    module = checker()
    file = project_copy / 'experiments/sepd.edi'
    file.write_text(file.read_text() + '\n# phantom_feature 8.5\n')
    metadata = project_copy / 'project.edi'
    metadata.write_text(
        replaced(
            metadata.read_text(),
            '_metadata.description "',
            '_metadata.description "phantom_feature 8.5 ',
        )
    )
    settings = module.loaded_settings(project_copy)
    assert 'phantom_feature' not in settings, (
        ' comments and descriptive text must not become consumed feature tokens'
    )
    assert 'description' not in settings, (
        ' descriptive metadata cannot count as a consumed numeric setting'
    )
    assert 'broad_gauss_sigma_1' in settings, (
        ' real peak parameters must appear as consumed tokens'
    )
    assert 'tof_jorgensen_von_dreele' in settings, ' loaded type values must be exercise tokens'


@pytest.mark.parametrize('replacement', ['7.25(1)', '5.0'])
def test_loaded_settings_preserve_value_and_refined_state(project_copy, replacement):
    module = checker()
    before = module.loaded_settings(project_copy)
    file = project_copy / 'experiments/sepd.edi'
    text = file.read_text()
    assert '_instrument_profile.broad_gauss_sigma_1 5.0()' in text, (
        ' independent Si seed must have the declared starting parameter'
    )
    file.write_text(
        text.replace(
            '_instrument_profile.broad_gauss_sigma_1 5.0()',
            f'_instrument_profile.broad_gauss_sigma_1 {replacement}',
        )
    )
    after = module.loaded_settings(project_copy)
    assert before['broad_gauss_sigma_1'] != after['broad_gauss_sigma_1'], (
        ' snapshots must distinguish changes to the `value` or `refined` field'
    )
    assert before['calib_d_to_tof_linear'] == after['calib_d_to_tof_linear'], (
        ' changing one setting must not fabricate a delta on an unrelated token'
    )


def test_fullprof_diamond_measured_data_remains_byte_identical_after_refit():
    source = json.loads((FIXTURES / 'fullprof-objects.json').read_text())
    directory = ROOT / 'knowledge/verification/fullprof/pd-neut-tof_diamond-dream_basic'
    for name, expected in source['objects'].items():
        if not name.endswith('.dat'):
            continue  # system gates now reproduce every regenerated PRF/SUM pair.
        path = directory / name
        assert path.is_file(), ' diamond requires its independent FullProf reference files'
        assert blob_id(path) == expected, (
            ' diamond reference bytes must equal upstream FullProf artifacts'
        )


@pytest.mark.parametrize('changed_file', ['sepd.edi', 'second.edi'])
def test_loaded_settings_keep_multiple_occurrences_distinguishable(project_copy, changed_file):
    module = checker()
    first = project_copy / 'experiments/sepd.edi'
    second = project_copy / 'experiments/second.edi'
    second.write_text(first.read_text().replace('data_sepd', 'data_second', 1))
    before = module.loaded_settings(project_copy)
    selected = first.parent / changed_file
    selected.write_text(
        replaced(
            selected.read_text(),
            '_instrument_profile.broad_gauss_sigma_1 5.0()',
            '_instrument_profile.broad_gauss_sigma_1 7.25(1)',
        )
    )
    after = module.loaded_settings(project_copy)
    assert before['broad_gauss_sigma_1'] != after['broad_gauss_sigma_1'], (
        ' consumed snapshots must retain every occurrence across experiments'
    )


@pytest.mark.parametrize(
    'project_id',
    [
        'cosio-d20-s1',
        'pd-neut-tof-diamond-dream',
        'pd-neut-cwl',
        'pd_neut_cwl_lif_single',
        'pd-neut-cwl__single',
        'pd-neut-cwl_LiF_single',
        'pd-neut-cwl_lif-_single',
        'pd-neut-cwl_lif_start--2',
    ],
)
def test_executing_registry_refuses_obsolete_and_malformed_ids(tmp_path, project_id):
    target = tmp_path / 'docs/user/cli'
    target.mkdir(parents=True)
    (target / 'projects.yml').write_text(
        yaml.safe_dump({
            'schema': 1,
            'projects': [{'id': project_id, 'executing': True}],
        })
    )
    with pytest.raises(ValueError, match='project id'):
        checker().registry(tmp_path)


@pytest.mark.parametrize(
    'project_id',
    [
        'pd-neut-cwl_lif',
        'pd-neut-tof_diamond-dream_basic',
        'pd-xray-cwl_lif_single',
        'pd-neut-cwl_yap_3k',
        'pd-neut-tof_ncaf-wish-2bank_start-3',
        'pd-neut-cwl_cosio-d20_scan-3f',
    ],
)
def test_executing_registry_accepts_lowercase_page_stems_and_seed_variants(tmp_path, project_id):
    target = tmp_path / 'docs/user/cli'
    target.mkdir(parents=True)
    row = {'id': project_id, 'executing': True}
    (target / 'projects.yml').write_text(yaml.safe_dump({'schema': 1, 'projects': [row]}))
    assert checker().registry(tmp_path) == [row], (
        ' edi registry must accept the same owner ID grammar as kickoff'
    )


@pytest.mark.parametrize(
    'escape',
    [
        'none',
        'negated-guard',
        'disjunctive-guard',
        'disabled-job',
        'optional-job',
        'subset-command',
        'disabled-step',
        'conditional-step',
        'wrong-os',
        'missing-windows',
    ],
)
def test_hosted_registry_wiring_refuses_optional_and_wrong_platform_escapes(escape):
    # Independent contract fixture: the approved standard runners and positive SDK
    # fork boundary must execute the complete registry on every desktop platform.
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    job = {
        'runs-on': '${{ matrix.runner }}',
        'if': 'github.event.pull_request.head.repo.fork == false',
        'environment': 'crysta-source',
        'strategy': {
            'matrix': {
                'include': [
                    {'platform': 'Linux', 'runner': 'ubuntu-24.04'},
                    {'platform': 'macOS', 'runner': 'macos-15'},
                    {'platform': 'Windows', 'runner': 'windows-2022'},
                ]
            }
        },
        'steps': [{'run': 'pixi run cli-projects'}],
    }
    workflow = {'on': {'pull_request': {}}, 'jobs': {'cli': job}}
    if escape == 'none':
        assert_registry_wiring(manifest, workflow, routes=(('pull_request', 'main'),))
        return
    if escape == 'negated-guard':
        job['if'] = 'github.event.pull_request.head.repo.fork != false'
    elif escape == 'disjunctive-guard':
        job['if'] = 'github.event.pull_request.head.repo.fork == false || true'
    elif escape == 'disabled-job':
        job['if'] = False
    elif escape == 'optional-job':
        job['continue-on-error'] = True
    elif escape == 'subset-command':
        job['steps'][0]['run'] += ' --project incomplete'
    elif escape == 'disabled-step':
        job['steps'][0]['if'] = False
    elif escape == 'conditional-step':
        job['steps'][0]['if'] = 'some.optional.condition'
    elif escape == 'wrong-os':
        job['strategy']['matrix']['include'][1]['runner'] = 'ubuntu-24.04'
    elif escape == 'missing-windows':
        job['strategy']['matrix']['include'].pop()
    with pytest.raises(AssertionError):
        assert_registry_wiring(manifest, workflow, routes=(('pull_request', 'main'),))


@pytest.mark.parametrize('template', ['latp_312.dat', 'latp_304.dat'])
def test_settings_cli_exposes_loaded_sequential_conditions_by_item_name(tmp_path, template):
    target = tmp_path / 'project'
    shutil.copytree(FIXED / 'pd-xray-cwl_latp-bm01_scan/project', target)
    analysis = target / 'analysis/analysis.edi'
    analysis.write_text(
        replaced(analysis.read_text(), 'latp_312.dat', template)
        + '\n# _sequential_fit.phantom_sequence ignored\n'
        + '_sequential_fit.unknown_condition ignored\n'
    )
    result = subprocess.run(
        [sys.executable, str(ROOT / 'tools/checks/cli_projects.py'), '--settings', str(target)],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, 'The settings CLI must load and report a real scan project'
    settings = json.loads(result.stdout)
    for item, value in {
        'data_dir': 'experiments/bm01_scan',
        'file_pattern': '*.dat',
        'reverse': 'true',
        'template_file': template,
    }.items():
        assert settings.get(item) == {
            f'analysis/analysis.edi:_sequential_fit.{item}': {'value': value}
        }, 'Loaded sequential conditions use item-named tokens with exact saved values'
    assert template not in settings, (
        'A sequential file name is a value rather than an exercise token'
    )
    assert 'phantom_sequence' not in settings and 'unknown_condition' not in settings, (
        'Comments and sequential fields ignored by the real loader cannot become exercise tokens'
    )
