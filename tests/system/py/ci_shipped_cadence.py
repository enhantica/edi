"""Observe rendered suite steps without starting their builds or numerical suites."""

from __future__ import annotations

import difflib
import json
import os
import re
import shlex
import sys
import tomllib
from functools import cache
from pathlib import Path

import yaml

from tests.fixtures.ci_cadence.linux_changes import (
    REQUIRED_TASK_CHANGES,
    SYSTEM_JOB_MINUTES,
    TASKS,
)
from tests.fixtures.fast_ci.workflow import run_shell
from tests.system.py.ci_execution_contract import (
    contexts,
    prerequisites_ready,
    render,
    run_settings,
    task_commands,
    triggers_for,
    value,
)
from tests.system.py.ci_script_execution import retains_work

SCRIPT_CHANGES = (
    Path(__file__).resolve().parents[2] / 'fixtures/ci_cadence/script-changes.diff'
).read_text(encoding='utf-8')

SUITE_STEPS = {
    'crysta': {'Hidden numerical suite (cpp surface)', 'Hidden numerical suite (Python tiers)'},
    'edi': {
        'Tests (declared group, C++ unit, unit and integration)',
        'Tests (declared group, system part)',
        'C++ unit tests',
        "The app group's Python tests (tests/integration/app)",
    },
}


def started(workflow, event, scheduled):
    """The nightly clock starts a workflow without a schedule by hand (dev-nightly.yml)."""
    if event == 'schedule' and 'schedule' not in triggers_for(workflow):
        return 'workflow_dispatch', True
    return event, scheduled


def suite_steps(workflow, event, platform, repo, *, release=False):
    event, scheduled = started(workflow, event, scheduled=False)
    for name, job, context, actual in contexts(
        workflow, event, names=False, release=release, scheduled_dispatch=scheduled
    ):
        if (
            actual != platform
            # A report's step has the name of the step whose result it reads.
            or name.startswith('report-')
            or not value(job.get('if'), context)
            or not prerequisites_ready(workflow, job, context)
        ):
            continue
        ctx = with_job_settings(job, context)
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
    # The parts of a job share one key and run the same command, so one part stands for them.
    required = {
        key: (key, job, step, ctx)
        for key, job, step, ctx in suite_steps(baseline, event, platform, repo, release=release)
    }.values()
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
    event, scheduled = started(workflow, event, scheduled)
    return {
        (
            name,
            json.dumps({k: v for k, v in ctx.items() if k.startswith('matrix.')}, sort_keys=True),
        ): (job, with_job_settings(job, ctx) if platform == 'linux-64' else ctx, platform)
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


def with_job_settings(job, ctx):
    return ctx | {
        'env.' + key: render(setting, ctx) for key, setting in job.get('env', {}).items()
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
    script = re.sub(r'[ \t]*\\\n[ \t]*', ' ', script)  # the shell joins such lines too
    return '\n'.join(
        line.strip()
        for line in script.splitlines()
        if line.strip() and not line.lstrip().startswith('#')
    )


def linux_steps(workflow, event, *, release=False, scheduled=False, titles=None):
    """Read each Linux job's required commands with their shell, settings and condition."""
    result = {}
    for (name, matrix), (job, ctx, platform) in linux_jobs(
        workflow,
        event,
        release=release,
        scheduled=scheduled,
    ).items():
        if platform != 'linux-64' or job.get('continue-on-error'):
            continue
        if titles is not None and not any(step.get('name') in titles for step in job['steps']):
            result[name, matrix] = {}
            continue
        steps = {}
        for step in non_suite_gates(job, ctx, 'edi', titles=titles):
            title = step['name']
            assert sum(item.get('name') == title for item in job['steps']) == 1, (
                'A Linux job must not duplicate a required gate name'
            )
            assert not step.get('continue-on-error'), 'Linux gate failures remain required'
            shell, env = run_settings(workflow, job, step, ctx)
            steps[title] = {
                'command': command_text(render(step['run'], ctx)),
                'shell': shell,
                'env': env,
                'if': step.get('if'),
            }
        result[name, matrix] = steps
    return result


# The part of a job that a matrix copy runs. The shard plan has its own tests.
PART_SETTINGS = {'SHARD', 'STATIC_PART', 'EDI_APP_TEST_PART'}


PART_CHOICE = re.compile(
    r'case "([^"]*)" in true\) ;; '
    r"false\) echo 'Another part runs this check\.'; exit 0 ;; "
    r"\*\) echo 'No part runs [a-z_]+\.' >&2; exit 1 ;; esac\n"
)


def this_part(command):
    """Return the command after the line that chooses the part, or None in another part."""
    choice = PART_CHOICE.search(command)
    if choice is None:
        return command
    if choice[1] == 'false':
        return None
    assert choice[1] == 'true', 'A step that chooses its part belongs to a named one'
    return command[: choice.start()] + command[choice.end() :]


def steps_by_job(steps):
    """Join a job's matrix copies; a step they share has one command and one set of settings."""
    joined = {}
    for (name, _), found in steps.items():
        for title, step in found.items():
            command = this_part(step['command'])
            if command is None:
                continue
            kept = {
                **step,
                'command': command,
                'env': {k: v for k, v in step['env'].items() if k not in PART_SETTINGS},
            }
            assert joined.setdefault(name, {}).setdefault(title, kept) == kept, (
                f'Every part of {name} runs the same command: {title}'
            )
    return joined


def replaced(text, replacements):
    for before, after in replacements:
        assert before in str(text), f'A named change starts from the accepted words: {before!r}'
        text = text.replace(before, after)
    return text


def step_errors(accepted, actual, changes):
    """Compare each accepted step with today's, apart from the changes named with their reason."""
    errors = []
    added = changes['added settings']
    for job, steps in accepted.items():
        for title, before in steps.items():
            change = changes['steps'].get((job, title), {})
            if change.get('dropped'):
                continue
            current_job = change.get('job', job)
            now = actual.get(current_job, {}).get(title)
            if now is None:
                errors.append(f'{job}: {title}: gone')
                continue
            wanted = {
                part: replaced(before[part], change.get(part, ()))
                for part in ('command', 'shell', 'if')
            }
            errors.extend(
                f'{job}: {title}: another {part}'
                for part in ('command', 'shell', 'if')
                if now[part] != wanted[part]
            )
            env = {
                **before['env'],
                **changes['changed settings'],
                **changes.get('job settings', {}).get(job, {}),
                **change.get('settings', {}),
            }
            env = {k: v for k, v in env.items() if k not in change.get('without', ())}
            if current_job in SYSTEM_JOB_MINUTES:
                env['JOB_MINUTES'] = str(SYSTEM_JOB_MINUTES[current_job])
            for key in sorted(env.keys() | now['env'].keys()):
                value = now['env'].get(key)
                expected = [env[key]] if key in env else added.get(key, set())
                if value not in expected:
                    errors.append(f'{job}: {title}: setting {key} is {value!r}')
    return errors


def system_job_budget_errors(workflow):
    errors = []
    for name, minutes in SYSTEM_JOB_MINUTES.items():
        job = workflow['jobs'].get(name, {})
        env_minutes = job.get('env', {}).get('JOB_MINUTES')
        if str(env_minutes) != str(minutes):
            errors.append(f'{name}: JOB_MINUTES must be {minutes}, got {env_minutes!r}')
        timeout = job.get('timeout-minutes')
        if type(timeout) is not int or timeout != minutes:
            errors.append(f'{name}: timeout-minutes must be {minutes}, got {timeout!r}')
        for step in job.get('steps', []):
            override = step.get('env', {})
            if 'JOB_MINUTES' in override and str(override['JOB_MINUTES']) != str(minutes):
                errors.append(f'{name}: {step.get("name")}: JOB_MINUTES must stay {minutes}')
    return errors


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
    manifest = snapshot['files']['pixi.toml']
    environments = {'default', *tomllib.loads(manifest).get('environments', {})}
    errors = []
    selected = accepted_linux_tasks(snapshot['files']['.github/workflows/ci.yml'], event)
    # Preserve each accepted task's actual dependency commands, including feature
    # environments. Activation pins are separately governed and are not task code.
    for environment in sorted(environments):
        old = task_commands(manifest, environment)
        actual = task_commands(actual_manifest, environment)
        for task, commands in old.items():
            if task in selected and not named_task_change(actual.get(task), commands):
                errors.append('changed Linux task closure ' + environment + ':' + task)
    for path, source in snapshot['execution_sources'].items():
        actual = read_source(path)
        if not retains_work(path, source, actual) and not named_script_change(
            path, source, actual
        ):
            errors.append('reduced frozen execution work ' + path)
    return errors


def named_task_change(actual, expected):
    """Compare exact commands and require the additions named as Linux gates."""
    if actual == expected and not any(name in REQUIRED_TASK_CHANGES for name, _, _ in expected):
        return True
    return actual == [
        (name, replaced(command, TASKS.get(name, ())), settings)
        for name, command, settings in expected
    ]


def script_change(path, accepted, actual):
    return ''.join(
        difflib.unified_diff(
            accepted.splitlines(keepends=True),
            actual.splitlines(keepends=True),
            path,
            path,
            n=0,
        )
    )


def named_script_change(path, accepted, actual):
    """Admit exactly the change that script-changes.diff shows for this script."""
    change = script_change(path, accepted, actual)
    return bool(change) and change in SCRIPT_CHANGES


@cache
def accepted_linux_tasks(source, event):
    return frozenset(selected_linux_tasks(yaml.safe_load(source), event))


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
