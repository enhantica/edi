"""Local producer sequencing and immutable run transport, independent of remote builds."""

from __future__ import annotations

import copy
import hashlib
import io
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import active, download_attempts, expression_value
from tests.fixtures.fast_ci.workflow import run_shell, workflow_shell
from tests.fixtures.native_process import environment_bash
from tests.fixtures.public_artifact_contract import CRYSTA_SDK_ARTIFACT

ROOT = Path(__file__).resolve().parents[3]
PRODUCER = '.github/workflows/crysta-sdk.yml'
INPUTS = (
    PRODUCER,
    '.github/actions/setup-pixi/action.yml',
    'tools/ci/crysta_sdk.py',
)


def document(path):
    return yaml.safe_load((ROOT / path).read_text())


def expanded_identity(template, *, platform='linux-64', pin='a7' * 20, recipe='c9' * 32):
    for name, value in {
        'matrix.platform': platform,
        'needs.resolve.outputs.sha': pin,
        'needs.resolve.outputs.recipe': recipe,
        'steps.toolchain.outputs.recipe': recipe,
    }.items():
        template = template.replace('${{ ' + name + ' }}', value)
    assert '${{' not in template, 'Producer identity cannot depend on another mutable context'
    return template


def current_run_download(action):
    steps = action['runs']['steps']
    downloads = download_attempts(steps)
    selected = downloads[0]['with']
    assert all(step['with'] == selected for step in downloads), (
        'Each retry downloads the same SDK artifact'
    )
    wait = steps[0]
    platform = '${{ inputs.platform }}'
    assert (
        wait.get('env', {}).get('GH_TOKEN') == '${{ github.token }}'
        and f'crysta_sdk_wait.py "{selected["name"]}" "{platform}"' in wait.get('run', '')
        and wait.get('if') == "inputs.already-ready != 'true'"
        and action['inputs']['already-ready']['default'] == 'false'
        and not wait.get('continue-on-error')
    ), 'SDK downloads wait for the same run and platform unless readiness was already proved'
    assert not any('cache' in step.get('uses', '') for step in steps), (
        'A consumer uses its producer artifact rather than cache availability'
    )
    assert selected.get('name') == (
        'edi-crysta-sdk-${{ inputs.platform }}'
        "${{ inputs.diagnostic == 'true' && '-diagnostic' || '' }}"
    ), 'Consumers select the exact platform SDK artifact for the requested run mode'
    assert selected.get('path') == 'crysta-sdk-archives', (
        'Consumers download SDK archives into their declared directory'
    )
    assert selected.get('run-id') in {None, '${{ github.run_id }}'}, (
        'Ordinary consumers cannot take an SDK from a foreign run'
    )
    assert selected.get('repository') in {None, '${{ github.repository }}'}, (
        'Ordinary consumers use artifacts from the current repository'
    )
    assert not selected.get('pattern') and not selected.get('merge-multiple'), (
        'Exact SDK downloads cannot merge wildcard artifact selections'
    )
    assert any(
        'CRYSTA_SDK_ARCHIVES=$GITHUB_WORKSPACE/crysta-sdk-archives' in step.get('run', '')
        and not step.get('if')
        and not step.get('continue-on-error')
        for step in steps[steps.index(downloads[-1]) + 1 :]
    ), 'The actual reader receives the downloaded archive directory'


def test_sdk_producer_serializes_platform_pin_and_recipe_without_cancelling_waiters():
    workflow = document(PRODUCER)
    triggers = workflow.get('on', workflow.get(True))
    assert set(triggers) == {'workflow_call'}, (
        'The SDK producer receives its immutable pin from a calling workflow'
    )
    build = workflow['jobs']['build']
    assert build['needs'] == 'resolve', (
        'The producer resolves immutable inputs before building SDK archives'
    )
    assert build['concurrency']['cancel-in-progress'] is False, (
        'A competing SDK request cannot cancel an existing producer'
    )
    assert build['concurrency']['queue'] == 'max', (
        'Concurrent SDK requests retain the full waiting queue'
    )
    group = build['concurrency']['group']
    cache = next(step for step in build['steps'] if step.get('id') == 'cache')
    assert not cache['with'].get('restore-keys'), 'Another recipe cannot satisfy the exact cache'
    assert cache['with']['path'] == 'crysta-sdk-archives', (
        'The platform cache restores the archive and its verification record together'
    )
    toolchain = next(step for step in build['steps'] if step.get('id') == 'toolchain')
    assert toolchain['env'] == {
        'RECIPE': '${{ needs.resolve.outputs.recipe }}',
        'SDK_PLATFORM': '${{ matrix.platform }}',
    }, 'The platform toolchain recipe extends the resolved source recipe on its own runner'
    assert build['steps'].index(toolchain) < build['steps'].index(cache), (
        'The cache key uses the toolchain recipe computed on the actual platform'
    )
    for identity, recipe_field in (
        (group, 'needs.resolve.outputs.recipe'),
        (cache['with']['key'], 'steps.toolchain.outputs.recipe'),
    ):
        keys = [
            expanded_identity(identity),
            expanded_identity(identity, platform='osx-arm64'),
            expanded_identity(identity, platform='win-64'),
            expanded_identity(identity, pin='b8' * 20),
            expanded_identity(identity, recipe='d0' * 32),
        ]
        assert len(set(keys)) == 5, 'Each platform, source or recipe change invalidates identity'
        for field in (
            'matrix.platform',
            'needs.resolve.outputs.sha',
            recipe_field,
        ):
            assert '${{ ' + field + ' }}' in identity, (
                'The identity challenge reaches its declared dimension'
            )


def write_verified_archive(path, pin, platform, recipe, defect):
    path.mkdir(parents=True)
    tested = {'cpp_tier': {'passed': 3, 'total': 3}, 'corpus': {'passed': 7, 'total': 7}}
    tree = '3b' * 20
    manifest = json.dumps({
        'source_sha': pin,
        'source_tree': tree,
        'platform': platform,
        'tested': tested,
    }).encode()
    archive = path / f'crysta-sdk-{pin}-{platform}.tar.gz'
    with tarfile.open(archive, 'w:gz') as package:
        member = tarfile.TarInfo('share/crysta-sdk/manifest.json')
        member.size = len(manifest)
        package.addfile(member, io.BytesIO(manifest))
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + '.sha256').write_bytes(
        f'{digest}  {archive.name}\n'.encode('ascii')
    )
    record = {
        'sha': pin,
        'tree': tree,
        'platform': platform,
        'archive_sha256': digest,
        'cpp_tests': '3/3',
        'corpus_cases': '7/7',
        'recipe': recipe,
        'run': 17,
        'attempt': 2,
        'job': f'crysta-sdk / crysta SDK · {platform}',
    }
    if defect == 'archive_sha256':
        archive.write_bytes(b'changed archive')
    elif defect:
        record[defect] = {'sha': '5a' * 20, 'recipe': '6b' * 32, 'platform': 'linux-64'}[defect]
    (path / f'crysta-sdk-{platform}.json').write_text(json.dumps(record), encoding='ascii')


def observe_sdk_availability(steps, root):  # noqa: PLR0914 - independent workflow and archive inputs
    pin, platform, recipe = 'a7' * 20, 'osx-arm64', 'c9' * 32
    cached, earlier, reuse, have = (
        next(step for step in steps if step.get('id') == name)
        for name in ('cached', 'earlier', 'reuse', 'have')
    )
    coordinate = {
        'SHA': '${{ needs.resolve.outputs.sha }}',
        'RECIPE': '${{ steps.toolchain.outputs.recipe }}',
        'SDK_PLATFORM': '${{ matrix.platform }}',
    }
    assert {key: cached['env'][key] for key in coordinate} == coordinate, (
        'Cache verification uses the selected platform, pin and toolchain recipe'
    )
    assert {key: have['env'][key] for key in coordinate} == coordinate, (
        'Downloaded archive verification uses the same platform, pin and toolchain recipe'
    )
    positions = [steps.index(step) for step in (cached, earlier, reuse, have)]
    assert positions == sorted(positions), 'Cache verification precedes earlier-run fallback'
    assert reuse['with'] == {
        'name': 'edi-crysta-sdk-${{ matrix.platform }}',
        'path': '${{ runner.temp }}/earlier-sdk',
        'run-id': '${{ steps.earlier.outputs.run }}',
        'github-token': '${{ github.token }}',
    }, 'The fallback downloads the exact platform artifact from the indexed run'
    assert earlier['env']['NAME'] == (
        'edi-crysta-sdk-index-${{ matrix.platform }}-${{ needs.resolve.outputs.sha }}'
        '-${{ steps.toolchain.outputs.recipe }}'
    ), 'The earlier-run lookup uses the same platform, pin and toolchain recipe'

    def run_step(step, world, env):
        assert step['shell'] == 'bash', 'SDK archive verification runs in the declared Bash shell'
        command = step['run'].replace(
            'python3 ', shlex.quote(Path(sys.executable).as_posix()) + ' '
        )
        return subprocess.run(
            [environment_bash(), '-e', '-c', command],
            cwd=world,
            env=env,
            capture_output=True,
            timeout=5,
            check=False,
        )

    for index, (cache_defect, download_defect, expected) in enumerate((
        ('', None, 'true'),
        ('sha', '', 'true'),
        (None, '', 'true'),
        (None, 'recipe', 'false'),
        ('platform', None, 'false'),
        ('archive_sha256', None, 'false'),
        (None, None, 'false'),
        ('missing', None, 'false'),
    )):
        world = root / str(index)
        tools = world / 'tools/ci'
        tools.mkdir(parents=True)
        for name in ('crysta_sdk.py', 'crysta_subject.py', 'crysta_sdk_record.py'):
            shutil.copyfile(ROOT / 'tools/ci' / name, tools / name)
        archives = world / 'crysta-sdk-archives'
        earlier_dir = world / 'earlier-sdk'
        output = world / 'output'
        if cache_defect is not None and cache_defect != 'missing':
            write_verified_archive(archives, pin, platform, recipe, cache_defect)
        if download_defect is not None:
            write_verified_archive(earlier_dir, pin, platform, recipe, download_defect)
        env = {
            **os.environ,
            'SHA': pin,
            'RECIPE': recipe,
            'SDK_PLATFORM': platform,
            'RUNNER_TEMP': world.as_posix(),
            'GITHUB_OUTPUT': output.as_posix(),
        }
        outputs = {('cache', 'cache-hit'): str(cache_defect is not None).lower()}
        outcome = 'skipped'
        if active(cached, 'push', outputs=outputs):
            verified = run_step(cached, world, env)
            outcome = 'success' if verified.returncode == 0 else 'failure'
        assert outcome == (
            'skipped' if cache_defect is None else 'failure' if cache_defect else 'success'
        ), f'The actual cache verifier checks the restored archive, including {cache_defect}'
        outputs['cached', 'outcome'] = outcome
        assert active(earlier, 'push', outputs=outputs, bindings={'inputs.diagnostic': False}) == (
            outcome != 'success'
        ), 'Only a missing or invalid archive looks up an earlier SDK'
        assert not active(
            earlier, 'push', outputs=outputs, bindings={'inputs.diagnostic': True}
        ), 'Diagnostics cannot borrow an earlier ordinary SDK'
        outputs['earlier', 'run'] = '17' if download_defect is not None else ''
        assert active(reuse, 'push', outputs=outputs) == (download_defect is not None), (
            'An earlier SDK is downloaded only after the index selects an actual run'
        )
        outputs['reuse', 'outcome'] = 'success' if download_defect is not None else 'skipped'
        env.update({
            name: str(expression_value(have['env'][name], 'push', outputs=outputs)).lower()
            for name in ('CACHED', 'DOWNLOADED')
        })
        result = run_step(have, world, env)
        assert result.returncode == 0 and output.read_text().splitlines() == [f'sdk={expected}'], (
            'The actual availability step accepts only verified cache or downloaded bytes'
        )
        assert archives.is_dir() == (expected == 'true'), (
            'Invalid archive bytes cannot remain in the cold builder output directory'
        )
        if download_defect is not None and expected == 'true':
            assert (
                not earlier_dir.exists() and (archives / f'crysta-sdk-{platform}.json').is_file()
            ), 'A verified earlier archive replaces the cache directory before publication'
        yield {**outputs, ('have', 'sdk'): expected}


def test_sdk_cold_and_warm_producers_publish_required_artifacts_only_after_success(tmp_path):
    build = document(PRODUCER)['jobs']['build']
    steps = build['steps']
    package = next(step for step in steps if 'sdk-pack' in step.get('run', ''))
    upload = next(
        step
        for step in steps
        if step.get('uses') == './.github/actions/store'
        and step.get('with', {}).get('artifact') == CRYSTA_SDK_ARTIFACT
    )
    assert steps.index(package) < steps.index(upload), (
        'SDK packaging finishes before its artifacts are uploaded'
    )
    assert upload['with']['artifact'] == CRYSTA_SDK_ARTIFACT, (
        'Producers publish the artifact for their exact matrix platform'
    )
    assert upload['with']['path'] == 'crysta-sdk-archives', (
        'Producers upload archives from their declared output directory'
    )
    assert upload['with'].get('if-no-files-found') == 'error', (
        'A producer with missing archives must fail rather than report artifact delivery'
    )
    store = document('.github/actions/store/action.yml')['runs']['steps']
    check = next(step for step in store if 'tools/ci/stored_source.py' in step.get('run', ''))
    action = next(step for step in store if step.get('uses') == 'actions/upload-artifact@v4')
    assert (
        store.index(check) < store.index(action) and action['with']['path'] == '${{ inputs.path }}'
    ), 'Cold and warm SDK publishers check the files delivered by the store action'
    for outputs in observe_sdk_availability(steps, tmp_path):
        bindings = {'inputs.diagnostic': False}
        assert active(package, 'workflow_dispatch', outputs=outputs, bindings=bindings) == (
            outputs['have', 'sdk'] == 'false'
        ), 'Missing or invalid archives rebuild, and verified archives skip packaging'
        assert active(upload, 'workflow_dispatch', outputs=outputs, bindings=bindings), (
            'A warm producer still exports qualified bytes for its own consumers'
        )
        assert not active(
            upload,
            'workflow_dispatch',
            outputs=outputs,
            bindings=bindings,
            states={'qualification': 'failure'},
        ), 'A failed qualification cannot publish an SDK artifact'


@pytest.mark.parametrize('platform', ['linux-64', 'osx-arm64', 'win-64'])
@pytest.mark.parametrize('index', range(13))
def test_sdk_producer_rejects_missing_empty_changed_and_misdirected_outputs(  # noqa: PLR0914 - independent payload and runner evidence
    tmp_path, platform, index
):
    workflow = document(PRODUCER)
    job = workflow['jobs']['build']
    steps = job['steps']
    guard = next(
        step
        for step in steps
        if step.get('env', {}).get('CRYSTA_SDK_PLATFORM') == '${{ matrix.platform }}'
        and 'crysta-sdk-archives' in step.get('run', '')
    )
    upload = next(
        step
        for step in steps
        if step.get('uses') == './.github/actions/store'
        and step.get('with', {}).get('artifact') == CRYSTA_SDK_ARTIFACT
    )
    assert steps.index(guard) < steps.index(upload), (
        'Complete output validation precedes every SDK artifact upload'
    )
    for hit in ('false', 'true'):
        assert active(guard, 'workflow_dispatch', outputs={('cache', 'cache-hit'): hit}), (
            'Every cold and warm artifact crosses the same complete-output boundary'
        )
    assert guard['env']['SHA'] == '${{ needs.resolve.outputs.sha }}', (
        'Output validation uses the source identity resolved by this run'
    )
    assert guard['env']['CRYSTA_SDK_PLATFORM'] == '${{ matrix.platform }}', (
        'Sdk producer rejects missing empty changed and misdirected outputs.'
    )
    pin = 'a7' * 20
    archive = f'crysta-sdk-{pin}-{platform}.tar.gz'
    checksum = archive + '.sha256'
    authored = b'independent opaque archive transport, not a scientific SDK'
    files = {
        archive: authored,
        checksum: (hashlib.sha256(authored).hexdigest() + '  ' + archive + '\n').encode(),
    }
    mutations = [
        (None, None),
        *[(name, None) for name in files],
        *[(name, b'') for name in files],
        (archive, b'changed archive'),
        (archive, b'foreign-sdk-only'),
        (checksum, b'foreign-checksum-only'),
        (checksum, b'0' * 64 + b'  ' + archive.encode() + b'\n'),
        (checksum, files[checksum] * 2),
        (checksum, files[checksum] + b'extra record\n'),
        (checksum, files[checksum].replace(archive.encode(), b'../external.tar.gz')),
        (
            checksum,
            (hashlib.sha256(authored).hexdigest() + '  other-archive.tar.gz\n').encode(),
        ),
    ]
    assert len(mutations) == 13, 'Every independent transport damage remains declared'
    name, replacement = mutations[index]
    world = tmp_path / platform / str(index)
    destination = world / 'crysta-sdk-archives'
    destination.mkdir(parents=True)
    for member, data in files.items():
        if member != name or replacement is not None:
            (destination / member).write_bytes(replacement if member == name else data)
    if name == checksum and b'other-archive' in (replacement or b''):
        (destination / 'other-archive.tar.gz').write_bytes(authored)
        (destination / archive).write_bytes(b'unverified replacement')
    script = world / 'qualify.sh'
    script.write_text(guard['run'], encoding='utf-8')
    result = run_shell(
        workflow_shell(workflow, job, guard),
        script,
        world,
        {
            **{key: value for key, value in os.environ.items() if key.casefold() != 'platform'},
            'SHA': pin,
            'Platform': 'x64',
            'CRYSTA_SDK_PLATFORM': platform,
        },
        timeout=5,
    )
    assert result.returncode != 97, (
        'The source filter must open its fixture lists before checking the SDK output'
    )
    assert (result.returncode == 0) == (name is None), (
        'The actual producer must reject missing, empty, corrupt or wrong-file '
        f'checksum transport: {platform} {name}'
    )


@pytest.mark.parametrize('changed', INPUTS)
def test_sdk_recipe_invalidates_every_local_producer_build_input(tmp_path, changed):
    steps = document(PRODUCER)['jobs']['resolve']['steps']
    recipe = next(step['run'] for step in steps if step.get('id') == 'recipe')
    added_inputs = (
        '.github/actions/crysta-source/action.yml',
        'tools/ci/pixi-launcher.sh',
        'tools/ci/crysta_sdk_record.py',
        'tools/ci/crysta_subject.py',
        'tools/ci/crysta_fetch.py',
    )
    for name in (*INPUTS, *added_inputs):
        path = tmp_path / name
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / name, path)
    output = tmp_path / 'output'

    def resolve():
        output.write_text('')
        result = subprocess.run(
            [environment_bash(), '-e', '-c', recipe],
            cwd=tmp_path,
            env={**os.environ, 'GITHUB_OUTPUT': str(output)},
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        assert result.returncode == 0, 'The actual declared producer recipe must execute'
        fields = dict(line.split('=', 1) for line in output.read_text().splitlines())
        assert len(fields['sha']) == 64, (
            'The SDK build recipe is identified by a complete SHA256 digest'
        )
        return fields['sha']

    before = resolve()
    challenges = (changed, *added_inputs) if changed == PRODUCER else (changed,)
    for name in challenges:
        path = tmp_path / name
        original = path.read_bytes()
        path.write_bytes(original + b'\n# independent recipe invalidation control\n')
        assert resolve() != before, (
            f'Changed producer input {name} cannot reuse the old SDK recipe'
        )
        path.write_bytes(original)


def test_sdk_consumers_bind_same_run_artifacts_and_refuse_foreign_transport():
    for filename, routes in (
        ('installers.yml', {'installers': {'pin', 'preview-version', 'crysta-sdk'}}),
        ('pages.yml', {'docs': {'pin', 'crysta-sdk'}, 'wasm': {'pin', 'crysta-sdk'}}),
        ('coverage.yml', {'coverage': {'pin', 'crysta-sdk'}}),
    ):
        jobs = document('.github/workflows/' + filename)['jobs']
        assert jobs['crysta-sdk']['uses'] == './.github/workflows/crysta-sdk.yml', (
            'Each SDK-dependent workflow starts the same qualified build'
        )
        for name, needs in routes.items():
            assert set(jobs[name]['needs']) == needs, (
                'Each SDK consumer waits for its own workflow SDK call before allocation'
            )
    action = document('.github/actions/crysta-sdk/action.yml')
    current_run_download(action)
    for mutation in ('run-id', 'repository', 'name', 'cache', 'optional', 'always-retry'):
        changed = copy.deepcopy(action)
        download = download_attempts(changed['runs']['steps'])[-1]
        if mutation == 'cache':
            download['uses'] = 'actions/cache/restore@v4'
        elif mutation == 'optional':
            download['continue-on-error'] = True
        elif mutation == 'always-retry':
            download.pop('if')
        else:
            download['with'][mutation] = 'foreign'
        with pytest.raises(AssertionError):
            current_run_download(changed)


def test_release_sdk_download_uses_the_exact_qualified_installer_run():
    steps = document('.github/workflows/release-publish.yml')['jobs']['publish']['steps']
    promotion = next(step for step in steps if 'tools/release/promote.py' in step.get('run', ''))
    download = next(
        step
        for step in steps
        if step.get('uses') == 'actions/download-artifact@v4'
        and step.get('with', {}).get('pattern') == '*crysta-sdk-[low]*'
    )
    assert steps.index(promotion) < steps.index(download), (
        'Installer promotion is validated before downloading qualified SDK artifacts'
    )
    assert promotion['env']['INSTALLER_RUN'] == '${{ inputs.installer_run }}', (
        'Promotion validation receives the explicitly selected installer run'
    )
    assert download['with']['run-id'] == '${{ inputs.installer_run }}', (
        'Release SDK downloads use the explicitly qualified installer run'
    )
    assert download['with']['github-token'] == '${{ github.token }}', (
        'Qualified artifact downloads authenticate with the current repository token'
    )
    assert download['with']['merge-multiple'] is True, (
        'Release downloads merge the qualified platform archives into one directory'
    )
    assert download['with']['path'] == 'crysta-sdk-archives', (
        'Release SDK archives arrive in the declared consumer directory'
    )
    assert not any('cache' in step.get('uses', '') for step in steps), (
        'Publication must not substitute an opportunistic cache for qualified run artifacts'
    )


def test_native_sdk_matrix_and_windows_compiler_match_the_declared_platform_contract():
    from tests.fixtures.e09_t75_workflow import resolve_runner_matrix  # noqa: PLC0415

    jobs = document(PRODUCER)['jobs']
    build = resolve_runner_matrix(jobs['build'], None, resolver=jobs['resolve'])
    matrix = {row['platform']: row['runner'] for row in build['strategy']['matrix']['include']}
    assert matrix == {
        'linux-64': 'ubuntu-24.04',
        'osx-arm64': 'macos-15',
        'win-64': 'windows-2022',
    }, 'All native SDK platforms have an explicit matching architecture and supported host'
    assert build['strategy']['fail-fast'] is False, (
        'One platform failure cannot cancel another platform qualification'
    )
    steps = build['steps']
    compiler = next(step for step in steps if step.get('uses') == 'ilammy/msvc-dev-cmd@v1')
    assert compiler['if'] == "runner.os == 'Windows'", (
        'The Visual Studio environment is selected only on the actual Windows SDK host'
    )
    assert compiler['with']['toolset'] == '14.44', (
        'The SDK compiler toolset matches the locked Windows installer ABI family'
    )
    install = next(step for step in steps if step.get('uses') == './.github/actions/setup-pixi')
    pack = next(step for step in steps if 'sdk-pack' in step.get('run', ''))
    assert steps.index(compiler) < steps.index(install) < steps.index(pack), (
        'The selected compiler is active before required binding installation and full SDK pack'
    )
    assert '--skip crysta' not in str(install) + str(pack), (
        'Required binding-backed corpus policy remains installed rather than bypassed'
    )


def test_minimal_producer_checkout_does_not_remove_engine_qualification_inputs():
    steps = document(PRODUCER)['jobs']['build']['steps']
    checkout = next(step for step in steps if step.get('uses') == 'actions/checkout@v5')
    sparse = checkout['with']['sparse-checkout'].splitlines()
    assert checkout['with']['sparse-checkout-cone-mode'] is False, (
        'The SDK producer uses the declared explicit sparse checkout grammar'
    )
    assert set(sparse) == {'/*', '!/tests/', '!/docs/', '!/website/'}, (
        'Only unrelated Edi render/test trees are omitted from the local producer checkout'
    )
    engine = next(step for step in steps if step.get('uses') == './.github/actions/crysta-source')
    assert engine['with']['sha'] == '${{ needs.resolve.outputs.sha }}', (
        'The independent engine checkout binds the exact resolved pin'
    )
    bootstrap = document('.github/actions/crysta-source/action.yml')['runs']['steps']
    assert any('crysta_fetch.py "$SHA"' in step.get('run', '') for step in bootstrap), (
        'The source action calls the full-tree pin fetch and verifies it before packaging'
    )
    pack = next(step for step in steps if 'sdk-pack' in step.get('run', ''))
    assert '"$RUNNER_TEMP/crysta"' in pack['run'] and 'cpp-ci sdk-pack' in pack['run'], (
        'Qualification executes the owning engine recipe with all its declared cases'
    )


def test_compiler_cache_precedes_install_and_is_keyed_by_actual_engine_lock(tmp_path):
    steps = document(PRODUCER)['jobs']['build']['steps']
    inputs = next(step for step in steps if step.get('id') == 'compiler-inputs')
    cache = next(
        step
        for step in steps
        if step.get('with', {}).get('path') == '${{ runner.temp }}/crysta-ccache'
    )
    install = next(step for step in steps if step.get('uses') == './.github/actions/setup-pixi')
    pack = next(step for step in steps if 'sdk-pack' in step.get('run', ''))
    assert steps.index(inputs) < steps.index(cache) < steps.index(install) < steps.index(pack), (
        'Compiler objects are restored before required package installation and SDK compilation'
    )
    key, restore = cache['with']['key'], cache['with']['restore-keys']
    for identity in (key, restore):
        assert (
            '${{ matrix.platform }}' in identity
            and '${{ steps.compiler-inputs.outputs.lock }}' in identity
        ), 'Compiler-cache reuse preserves platform and actual engine lock identity'
    assert (
        '${{ needs.resolve.outputs.sha }}' in key
        and '${{ needs.resolve.outputs.sha }}' not in restore
    ), 'Writes retain source identity and cross-pin restores remain compiler-validated'
    engine = tmp_path / 'crysta'
    engine.mkdir()
    jobs = engine / 'tools' / 'ci' / 'build-jobs.sh'
    jobs.parent.mkdir(parents=True)
    jobs.write_text("printf '%s\\n' 4\n", encoding='utf-8', newline='\n')
    output, environment = tmp_path / 'output', tmp_path / 'environment'
    observed = []
    for content in (b'actual engine ABI lock', b'changed actual engine ABI lock'):
        (engine / 'pixi.lock').write_bytes(content)
        output.write_text('')
        result = subprocess.run(
            [environment_bash(), '-e', '-c', inputs['run']],
            cwd=tmp_path,
            env={
                **os.environ,
                'RUNNER_TEMP': str(tmp_path),
                'GITHUB_OUTPUT': str(output),
                'GITHUB_ENV': str(environment),
            },
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        assert result.returncode == 0, (
            'The actual engine-lock identity step executes independently'
        )
        fields = dict(line.split('=', 1) for line in output.read_text().splitlines())
        assert fields['lock'] == hashlib.sha256(content).hexdigest(), (
            'The cache fingerprint comes from the cloned engine lock bytes, not the Edi host lock'
        )
        observed.append(fields['lock'])
    assert observed[0] != observed[1], (
        'Changing the actual engine lock invalidates the exact object-cache identity'
    )


def test_future_sdk_publication_retains_all_promoted_platform_artifacts():
    publisher = document('.github/workflows/release-publish.yml')['jobs']['publish']['steps']
    copy = next(
        step['run']
        for step in publisher
        if 'publication/assets' in step.get('run', '') and 'crysta-sdk-' in step['run']
    )
    assert 'win-64' in copy and 'linux-64' in copy and 'osx-arm64' in copy, (
        'Future publication carries all qualified platform SDKs from the promoted run'
    )


def compiler_cache_path_policy(workflow):
    build = workflow['jobs']['build']
    assert 'CCACHE_BASEDIR' not in workflow.get('env', {}), (
        'Workflow-wide cache configuration cannot rewrite absolute fixture source paths'
    )
    assert 'CCACHE_BASEDIR' not in build.get('env', {}), (
        'Producer job cache configuration preserves actual absolute __FILE__ identities'
    )
    for step in build['steps']:
        assert 'CCACHE_BASEDIR' not in step.get('env', {}), (
            'Individual producer steps cannot enable unsafe fixture path rewriting'
        )
        assert not re.search(r'CCACHE_BASEDIR\s*=', step.get('run', '')), (
            'Shell environment writes cannot restore unsafe cache base-directory rewriting'
        )
    setup = next(step for step in build['steps'] if step.get('id') == 'compiler-inputs')
    assert 'CCACHE_COMPILERCHECK=content' in setup['run'], (
        'Cross-pin cache reuse checks actual compiler bytes while preserving source-path semantics'
    )


def test_compiler_cache_preserves_absolute_fixture_paths_and_rejects_unsafe_rewrites():
    workflow = document(PRODUCER)
    compiler_cache_path_policy(workflow)
    for location in ('workflow', 'job', 'step', 'shell'):
        changed = copy.deepcopy(workflow)
        build = changed['jobs']['build']
        if location == 'workflow':
            changed.setdefault('env', {})['CCACHE_BASEDIR'] = '${{ runner.temp }}'
        elif location == 'job':
            build.setdefault('env', {})['CCACHE_BASEDIR'] = '${{ runner.temp }}'
        elif location == 'step':
            build['steps'][0].setdefault('env', {})['CCACHE_BASEDIR'] = '${{ runner.temp }}'
        else:
            build['steps'].append({'run': 'echo "CCACHE_BASEDIR=$RUNNER_TEMP" >> "$GITHUB_ENV"'})
        with pytest.raises(AssertionError):
            compiler_cache_path_policy(changed)


def windows_checkout_guard(steps):
    checkout = next(step for step in steps if step.get('uses') == 'actions/checkout@v5')
    guards = [step for step in steps if 'core.longpaths' in step.get('run', '')]
    assert len(guards) == 1, 'One explicit long-path setup precedes checkout'
    guard = guards[0]
    assert steps.index(guard) < steps.index(checkout), (
        'Git needs long-path support before checkout populates its index'
    )
    assert guard.get('if') == "runner.os == 'Windows'", (
        'Long-path configuration applies only to the Windows runner'
    )
    assert guard['run'].split() == ['git', 'config', '--global', 'core.longpaths', 'true'], (
        'The Windows setup enables long paths without changing other Git settings'
    )
    assert all('core.protectntfs' not in step.get('run', '').casefold() for step in steps), (
        'SDK checkout preserves Git protection against Windows device names'
    )
    return guard


def test_windows_checkout_enables_long_paths_with_ntfs_protection(tmp_path):
    steps = document(PRODUCER)['jobs']['build']['steps']
    guard = windows_checkout_guard(steps)
    isolated = {**os.environ, 'GIT_CONFIG_GLOBAL': str(tmp_path / 'global-git-config')}
    result = subprocess.run(
        [environment_bash(), '-e', '-c', guard['run']],
        env=isolated,
        capture_output=True,
        check=False,
        timeout=5,
    )
    assert result.returncode == 0, 'The actual pre-checkout commands must execute independently'
    value = subprocess.check_output(
        ['git', 'config', '--global', 'core.longpaths'], env=isolated, text=True
    )
    assert value.strip() == 'true', 'The checkout process inherits Windows long-path support'
    for mutation in ('late', 'no-windows', 'disabled', 'disable-protection'):
        changed = copy.deepcopy(steps)
        index = steps.index(guard)
        if mutation == 'late':
            changed.append(changed.pop(index))
        elif mutation == 'no-windows':
            changed[index]['if'] = "runner.os != 'Windows'"
        elif mutation == 'disabled':
            changed[index]['run'] = changed[index]['run'].replace('true', 'false')
        else:
            changed.insert(index, {'run': 'git config --global core.protectNTFS false'})
        with pytest.raises(AssertionError):
            windows_checkout_guard(changed)


def test_actual_sparse_checkout_omits_portable_fixture_and_keeps_producer_inputs(tmp_path):
    source, target = tmp_path / 'source', tmp_path / 'target'
    source.mkdir()
    experiment = 'tests/fixtures/fit_quality/gui/experiments/second.edi'
    files = {
        experiment: (ROOT / experiment).read_bytes(),
        'docs/index.md': b'documentation',
        'website/index.html': b'website',
        'pixi.toml': b'locked producer manifest',
        'tools/ci/crysta-source.sh': b'producer identity script',
        '.github/actions/setup-pixi/action.yml': b'producer setup action',
    }
    for name, data in files.items():
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    env = {**os.environ, 'GIT_CONFIG_GLOBAL': str(tmp_path / 'global-git-config')}

    def git(directory, *arguments):
        return subprocess.check_output(
            ['git', '-C', str(directory), *arguments], env=env, timeout=5
        ).strip()

    git(source, 'init', '-q', '--object-format=sha1')
    # Exercise the protection even when the test host is POSIX.
    git(source, 'config', '--global', 'core.protectNTFS', 'true')
    git(source, 'add', '.')
    git(
        source,
        '-c',
        'user.name=fixture',
        '-c',
        'user.email=fixture@example.invalid',
        'commit',
        '-qm',
        'independent sparse transport',
        '--no-gpg-sign',
    )
    assert (
        git(source, 'rev-parse', f'HEAD:{experiment}')
        == hashlib
        .sha1(
            f'blob {len(files[experiment])}\0'.encode() + files[experiment], usedforsecurity=False
        )
        .hexdigest()
        .encode()
    ), 'The real renamed fixture participates in protected index admission'
    git(source, 'clone', '-q', '--no-checkout', str(source), str(target))
    steps = document(PRODUCER)['jobs']['build']['steps']
    guard = windows_checkout_guard(steps)
    subprocess.run(
        [environment_bash(), '-e', '-c', guard['run']],
        env=env,
        check=True,
        capture_output=True,
        timeout=5,
    )
    assert git(target, 'config', '--bool', 'core.protectNTFS') == b'true', (
        'The actual Windows setup leaves Git protection enabled for sparse checkout'
    )
    checkout = next(step for step in steps if step.get('uses') == 'actions/checkout@v5')
    git(target, 'config', 'core.sparseCheckout', 'true')
    (target / '.git/info/sparse-checkout').write_text(checkout['with']['sparse-checkout'])
    git(target, 'read-tree', '-mu', 'HEAD')
    for name, data in files.items():
        if name.split('/')[0] in {'tests', 'docs', 'website'}:
            assert not (target / name).exists(), 'Excluded project fixtures are not materialized'
        else:
            assert (target / name).read_bytes() == data, 'Producer configuration remains complete'


def compiler_restore_scope(object_cache, archive_cache):
    prefixes = [
        line.strip() for line in object_cache['with']['restore-keys'].splitlines() if line.strip()
    ]
    assert prefixes == [
        'ccache2-crysta-sdk-${{ matrix.platform }}-${{ steps.compiler-inputs.outputs.lock }}-',
        'ccache2-crysta-sdk-${{ matrix.platform }}-',
    ], 'Compiler objects restore exact lock first, then the same platform with content validation'
    assert not archive_cache['with'].get('restore-keys'), (
        'A qualified SDK archive must never use the broader compiler-object fallback'
    )


def test_compiler_objects_cross_lock_fallback_never_escapes_platform_or_qualified_archive():
    steps = document(PRODUCER)['jobs']['build']['steps']
    objects = next(step for step in steps if step.get('id') == 'compiler-cache')
    archive = next(step for step in steps if step.get('id') == 'cache')
    compiler_restore_scope(objects, archive)
    for escape in ('cross-platform', 'broad', 'reordered', 'qualified-archive'):
        bad_objects, bad_archive = copy.deepcopy(objects), copy.deepcopy(archive)
        prefixes = bad_objects['with']['restore-keys'].splitlines()
        if escape == 'cross-platform':
            prefixes[-1] = 'ccache2-crysta-sdk-linux-64-'
        elif escape == 'broad':
            prefixes.append('ccache2-crysta-sdk-')
        elif escape == 'reordered':
            prefixes.reverse()
        else:
            bad_archive['with']['restore-keys'] = 'crysta-sdk-v4-${{ matrix.platform }}-'
        bad_objects['with']['restore-keys'] = '\n'.join(prefixes)
        with pytest.raises(AssertionError):
            compiler_restore_scope(bad_objects, bad_archive)


def no_ambiguous_windows_platform_environment(node):
    if isinstance(node, dict):
        environment = node.get('env', {})
        if isinstance(environment, dict):
            assert not any(str(name).casefold() == 'platform' for name in environment), (
                'SDK identities must use task-specific names instead of MSVC Platform aliases'
            )
        script = node.get('run', '')
        assert not isinstance(script, str) or not re.search(
            r'\$(?:platform\b|\{platform(?:[}:]))', script, re.IGNORECASE
        ), 'Windows workflow shell cannot read a case-ambiguous inherited Platform identity'
        for value in node.values():
            no_ambiguous_windows_platform_environment(value)
    elif isinstance(node, list):
        for value in node:
            no_ambiguous_windows_platform_environment(value)


@pytest.mark.parametrize('workflow', [PRODUCER, '.github/workflows/installers.yml'])
def test_windows_sdk_workflows_refuse_case_ambiguous_platform_environment_routes(workflow):
    source = document(workflow)

    def check(doc):
        for name, job in doc['jobs'].items():
            if name == 'resolve' and workflow == PRODUCER:
                assert job.get('runs-on') == 'ubuntu-24.04', (
                    'Cache resolution keeps its platform environment on Linux'
                )
        windows_routes = {
            name: job
            for name, job in doc['jobs'].items()
            if not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
        }
        no_ambiguous_windows_platform_environment({**doc, 'jobs': windows_routes})

    check(source)
    for spelling in ('PLATFORM', 'Platform', 'platform'):
        for scope in ('workflow', 'job', 'step'):
            changed = copy.deepcopy(source)
            job = next(
                job
                for job in changed['jobs'].values()
                if job.get('steps')
                and not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
            )
            target = changed if scope == 'workflow' else job if scope == 'job' else job['steps'][0]
            target.setdefault('env', {})[spelling] = '${{ matrix.platform }}'
            with pytest.raises(AssertionError, match='task-specific'):
                check(changed)
        changed = copy.deepcopy(source)
        windows = next(
            job
            for job in changed['jobs'].values()
            if job.get('steps')
            and not str(job.get('runs-on', '')).startswith(('ubuntu-', 'macos-'))
        )
        windows['steps'][0]['run'] = 'printf "%s" "$' + spelling + '"'
        with pytest.raises(AssertionError, match='case-ambiguous'):
            check(changed)


def test_runtime_audit_fetches_the_immutable_source_history_its_collection_reads():
    workflow = document('.github/workflows/ci.yml')
    audit = workflow['jobs']['audit']
    assert any('per-pr-audit' in step.get('run', '') for step in audit['steps']), (
        'Runtime audit fetches the immutable source history its collection reads.'
    )
    checkouts = [step for step in audit['steps'] if step.get('uses') == 'actions/checkout@v5']
    assert len(checkouts) == 1 and checkouts[0].get('with', {}).get('fetch-depth') == 0, (
        'Runtime audit fetches the immutable source history its collection reads.'
    )
