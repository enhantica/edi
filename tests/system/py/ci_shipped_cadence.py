"""Observe rendered suite steps without starting their builds or numerical suites."""

from __future__ import annotations

import hashlib
import json
import os
import re
import shlex
import sys
import tomllib

import yaml

from tests.fixtures.fast_ci.workflow import run_shell
from tests.system.py.ci_execution_contract import (
    contexts,
    prerequisites_ready,
    render,
    run_settings,
    task_commands,
    value,
)
from tests.system.py.ci_script_execution import retains_work

SUITE_STEPS = {
    'crysta': {'Hidden numerical suite (cpp surface)', 'Hidden numerical suite (Python tiers)'},
    'edi': {
        'Tests (declared group, C++ unit, unit and integration)',
        'Tests (declared group, system part)',
        'C++ unit tests',
        "The app group's Python tests (tests/integration/app)",
    },
}


def suite_steps(workflow, event, platform, repo, *, release=False):
    for name, job, ctx, actual in contexts(workflow, event, names=False, release=release):
        if (
            actual != platform
            or not value(job.get('if'), ctx)
            or not prerequisites_ready(workflow, job, ctx)
        ):
            continue
        for step in job.get('steps', []):
            if step.get('name') in SUITE_STEPS[repo] and value(step.get('if'), ctx):
                if repo == 'edi' and name in {
                    'app',
                    'app-macos',
                    'app-windows',
                    'native',
                    'native-macos',
                    'native-windows',
                    'core',
                    'core-macos',
                    'core-windows',
                    'linux',
                    'macos',
                    'windows',
                    'test-linux',
                    'test-macos',
                    'test-windows',
                }:
                    identity = ('desktop', actual)
                else:
                    matrix = json.dumps(
                        {k: v for k, v in ctx.items() if k.startswith('matrix.')}, sort_keys=True
                    )
                    # Frames compare the same shard identity across the split jobs.
                    identity = ('system' if name == 'system-macos' else name, matrix)
                yield (*identity, step['name']), job, step, ctx


def invoke_step(tmp_path, workflow, job, step, ctx, *, failure=''):
    directory = tmp_path / str(len(list(tmp_path.iterdir())))
    directory.mkdir()
    calls = directory / 'calls.jsonl'
    program = directory / 'pixi'
    program.write_text(
        '#!' + sys.executable + '\n'
        'import json, os, sys\n'
        'with open(os.environ["CADENCE_CALLS"], "a") as f:\n'
        ' f.write(json.dumps({"argv":sys.argv[1:], "nightly":{k:v for k,v in os.environ.items() '
        'if k.endswith("_SKIP_NIGHTLY_GROUP") or k == "EDI_RUN_NIGHTLY_ONLY"}})+"\\n")\n'
        'sys.exit(23 if os.environ["CADENCE_FAILURE"] in sys.argv[1:] else 0)\n',
        newline='\n',
    )
    program.chmod(0o755)
    shell, env = run_settings(workflow, job, step, ctx)
    script = directory / 'step.sh'
    script.write_text(render(step['run'], ctx), encoding='utf-8')
    result = run_shell(
        shell or 'bash',
        script,
        directory,
        {
            **os.environ,
            **env,
            'PATH': str(directory) + ':/usr/bin:/bin',
            'CADENCE_CALLS': str(calls),
            'CADENCE_FAILURE': failure,
        },
        timeout=3,
    )
    observed = (
        [json.loads(line) for line in calls.read_text().splitlines()] if calls.exists() else []
    )
    return result.returncode, observed


def task_name(argv):
    args = iter(argv)
    if next(args, '') != 'run':
        return ''
    for token in args:
        if not token.startswith('-'):
            return token
        if token in {'-e', '--environment'}:
            next(args)
    return ''


def cadence_errors(tmp_path, baseline, actual, event, platform, repo, *, release=False):
    required = list(suite_steps(baseline, event, platform, repo, release=release))
    observed = {
        key: (job, step, ctx)
        for key, job, step, ctx in suite_steps(actual, event, platform, repo, release=release)
    }
    errors = []
    if not required:
        return ['empty accepted suite cohort']
    for key, old_job, old_step, old_ctx in required:
        if key not in observed:
            errors.append('missing suite ' + str(key))
            continue
        job, step, ctx = observed[key]
        if job.get('continue-on-error') or step.get('continue-on-error'):
            errors.append('advisory suite ' + str(key))
        before_rc, before = invoke_step(tmp_path, baseline, old_job, old_step, old_ctx)
        after_rc, after = invoke_step(tmp_path, actual, job, step, ctx)
        if before_rc or not before:
            errors.append('unobservable accepted suite ' + str(key))
            continue
        if (
            repo == 'edi'
            and key[0] == 'desktop'
            and key[2] == ('Tests (declared group, C++ unit, unit and integration)')
            and ctx['github.job'] in {'test-linux', 'test-macos', 'test-windows'}
        ):
            # The frozen core step repeated cpp-test. The separately matched
            # C++ step above now owns that invocation and its failure control.
            before = [call for call in before if task_name(call['argv']) != 'cpp-test']
            if ctx['github.job'] in {'test-linux', 'test-macos', 'test-windows'}:
                before = [
                    {**call, 'argv': ['run', '--skip-deps', *call['argv'][1:]]}
                    if call['argv'] == ['run', 'core-tests']
                    else call
                    for call in before
                ]
        if after_rc or any(call not in after for call in before):
            errors.append('lost selected invocation ' + str(key))
        for task in {task_name(call['argv']) for call in before}:
            failed_rc, _ = invoke_step(tmp_path, actual, job, step, ctx, failure=task)
            if not task or not failed_rc:
                errors.append('masked suite failure ' + str(key))
    return errors


def linux_jobs(workflow, event, *, release=False, scheduled=False):
    return {
        (
            name,
            json.dumps({k: v for k, v in ctx.items() if k.startswith('matrix.')}, sort_keys=True),
        ): (job, ctx, platform)
        for name, job, ctx, platform in contexts(
            workflow, event, names=False, release=release, scheduled_dispatch=scheduled
        )
        if not job.get('name', name).startswith((
            'performance',
            'wheels',
            'publish',
            'cli-native',
        ))
        and value(job.get('if'), ctx)
        and prerequisites_ready(workflow, job, ctx)
    }


def linux_condition(condition, ctx):
    # The accepted Darwin-only bootstrap consults committed fixture files. Assign
    # their presence here; neither value can enable that step on the Linux axis.
    condition = (
        re.sub(r'hashFiles\((?:format\([^()]*\)|[^()]*)\)', "'fixture-present'", str(condition))
        if isinstance(condition, str)
        else condition
    )
    return value(condition, ctx)


def non_suite_gates(job, ctx, repo, *, titles=None):
    for step in job.get('steps', []):
        title = step.get('name', '')
        if not title or (titles is not None and title not in titles):
            continue
        if (
            title not in SUITE_STEPS[repo]
            and not title.startswith((
                'Report',
                'Compiler cache',
                'ccache',
                'Python harness',
                'Coverage job summary',
                'Prepare',
            ))
            and 'pixi run' in step.get('run', '')
            and not step.get('continue-on-error')
            and linux_condition(step.get('if'), ctx)
        ):
            yield step


def command_text(script):
    return '\n'.join(
        line.strip()
        for line in script.splitlines()
        if line.strip() and not line.lstrip().startswith('#')
    )


def linux_gate_fingerprints(workflow, event, *, release=False, scheduled=False, titles=None):
    """Fingerprint reachable Linux commands and their resolved execution settings."""
    result = {}
    for (name, matrix), (job, context, platform) in linux_jobs(
        workflow,
        event,
        release=release,
        scheduled=scheduled,
    ).items():
        if platform != 'linux-64' or job.get('continue-on-error'):
            continue
        if titles is not None and not any(step.get('name') in titles for step in job['steps']):
            result[name + ' ' + matrix] = {}
            continue
        ctx = {
            **context,
            **{
                'env.' + key: render(setting, context)
                for key, setting in job.get('env', {}).items()
            },
        }
        steps = {}
        for step in non_suite_gates(job, ctx, 'edi', titles=titles):
            title = step['name']
            assert sum(item.get('name') == title for item in job['steps']) == 1, (
                'A Linux job must not duplicate a required gate name'
            )
            assert not step.get('continue-on-error'), 'Linux gate failures remain required'
            command = command_text(render(step['run'], ctx))
            shell, env = run_settings(workflow, job, step, ctx)
            spec = json.dumps([command, shell, env, step.get('if')], sort_keys=True)
            steps[title] = hashlib.sha256(spec.encode()).hexdigest()
        result[name + ' ' + matrix] = steps
    return result


# The handoff carries the observer when it was built, so its failure stops nobody (ADR-0121).
OPTIONAL_STEPS = {'Build the tutorial transaction observer for the system jobs'}


def linux_step_tasks(workflow, event, *, release=False, scheduled=False):
    """The Pixi tasks each reachable, required Linux step runs, by the step's name."""
    tasks = {}
    for job, context, platform in linux_jobs(
        workflow, event, release=release, scheduled=scheduled
    ).values():
        if platform != 'linux-64' or job.get('continue-on-error'):
            continue
        settings = {'env.' + k: render(v, context) for k, v in job.get('env', {}).items()}
        steps = [
            {k: v for k, v in step.items() if k != 'continue-on-error'}
            if step.get('name') in OPTIONAL_STEPS
            else step
            for step in job.get('steps', [])
        ]
        for step in non_suite_gates({**job, 'steps': steps}, {**context, **settings}, 'edi'):
            script = command_text(step['run']).replace('\\\n', '')
            tasks.setdefault(step['name'], set()).update(
                task_name(['run', *command.split()])
                for command in re.findall(r'pixi run ([^\n]*)', script)
                if '|| true' not in command
            )
    return tasks


def linux_gate_errors(baseline, actual, event, repo):
    expected = linux_jobs(baseline, event)
    observed = linux_jobs(actual, event)
    errors = []
    for key, (old_job, old_ctx, platform) in expected.items():
        if platform != 'linux-64':
            continue
        if key not in observed:
            errors.append('missing Linux job ' + str(key))
            continue
        job, ctx, current_platform = observed[key]
        if current_platform != 'linux-64' or job.get('continue-on-error'):
            errors.append('nonrequired Linux job ' + str(key))
        for step in non_suite_gates(old_job, old_ctx, repo):
            matches = [s for s in job.get('steps', []) if s.get('name') == step['name']]
            if len(matches) != 1:
                errors.append('missing or duplicated non-suite gate ' + step['name'])
                continue
            live = matches[0]
            if (
                live.get('if') != step.get('if')
                or not linux_condition(live.get('if'), ctx)
                or live.get('continue-on-error')
            ):
                errors.append('changed, skipped or advisory non-suite gate ' + step['name'])
            if command_text(render(live.get('run', ''), ctx)) != command_text(
                render(step['run'], old_ctx)
            ):
                errors.append('changed non-suite gate command ' + step['name'])
            if run_settings(actual, job, live, ctx) != run_settings(
                baseline, old_job, step, old_ctx
            ):
                errors.append('changed non-suite execution settings ' + step['name'])
    return errors


def linux_closure_errors(snapshot, actual_manifest, read_source, event):
    baseline = yaml.safe_load(snapshot['files']['.github/workflows/ci.yml'])
    manifest = snapshot['files']['pixi.toml']
    environments = {'default', *tomllib.loads(manifest).get('environments', {})}
    errors = []
    selected = selected_linux_tasks(baseline, event)
    # Preserve each accepted task's actual dependency commands, including feature
    # environments. Activation pins are separately governed and are not task code.
    for environment in sorted(environments):
        old = task_commands(manifest, environment)
        actual = task_commands(actual_manifest, environment)
        for task, commands in old.items():
            if task in selected and not catalogue_task_extension(actual.get(task), commands):
                errors.append('changed Linux task closure ' + environment + ':' + task)
    for path, source in snapshot['execution_sources'].items():
        if not retains_work(path, source, read_source(path)):
            errors.append('reduced frozen execution work ' + path)
    return errors


VERIFICATION = 'docs/dev/verification/*.py'
CATALOGUE_CHECKS = (
    'python tools/checks/example_catalogue.py --check && '
    'python tools/docs/feature_applicability.py --check && '
    'python tools/dev/example_metadata.py --check && '
    'python tools/comparison/fit_quality.py --check && '
    'python tools/checks/cli_projects.py && python tools/checks/save_round_trip.py && '
    'python -m pytest tests/fixtures/magnetic_family_loading/check_loader.py '
    'tests/fixtures/long_cell_fit/check_long_cell.py '
    'tests/fixtures/calc_recovery/check_project_edi_alias.py '
    'tests/fixtures/sc_fit_record/check_selected_population.py '
    'tests/fixtures/sc_fit_record/check_admission_cell.py --noconftest -o addopts= -q'
)
# A shipped command and the one that does its work now: more checks, more cases or a script that
# also prepares what the old command prepared.
REPLACED_COMMANDS = {
    (
        'core-tests',
        'python -m pytest tests/unit tests/integration --ignore=tests/integration/app -q',
    ): 'bash tools/ci/core-tests.sh',
    (
        'cli-projects',
        'python tools/dev/example_metadata.py --check && python tools/checks/cli_projects.py',
    ): CATALOGUE_CHECKS,
    (
        'notebook-convert',
        f'jupytext {VERIFICATION} docs/user/tutorials/*.py --from py:percent --to ipynb',
    ): (
        f'jupytext {VERIFICATION} --from py:percent --to ipynb'
        ' && python website/prepare_notebooks.py'
    ),
    ('group-app', 'python -m pytest tests/integration/app -q'): (
        'pixi run -e app --skip-deps python -m pytest tests/integration/app tests/system/app -q'
    ),
}
# What the tasks prepare first since then. Each only runs before the shipped commands.
ADDED_PREPARATION = {
    'icon-templates',
    'joint-series-prepare',
    'joint-series-seeded-prepare',
    'onboarding-capture',
    'onboarding-probes',
    'tutorial-transactions-ready',
}


def catalogue_task_extension(actual, expected):
    """Admit only the named replacements and preparation; every shipped command stays, in order."""
    if actual is None or actual == expected:
        return actual == expected
    required = [
        (name, REPLACED_COMMANDS.get((name, command), command), env)
        for name, command, env in expected
    ]
    kept = [
        entry
        for index, entry in enumerate(actual)
        if entry[0] not in ADDED_PREPARATION and entry not in actual[:index]
    ]
    return kept == required and actual[-1:] == required[-1:]


def selected_linux_tasks(workflow, event):
    tasks = set()
    for job, ctx, platform in linux_jobs(workflow, event).values():
        if platform != 'linux-64':
            continue
        for step in job.get('steps', []):
            if 'pixi run' not in step.get('run', '') or not linux_condition(step.get('if'), ctx):
                continue
            source = render(step.get('run', ''), ctx)
            if 'pixi run' not in source:
                continue
            source = source.replace('\\\n', '')
            for match in re.finditer(r'\bpixi\s+(run\s+[^\n]+)', source):
                # A task prefix can be inside command substitution; its closing shell
                # syntax is not part of the Pixi task name.
                words = shlex.shlex(match[1], posix=True)
                words.whitespace_split = True
                tasks.add(task_name(words))
    return tasks
