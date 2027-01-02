"""Review-11 F10/F13/F15: independent locks, writer admission and qualified bytes."""

from __future__ import annotations

import json
import subprocess
from shlex import split

import pytest
import yaml

from tests.integration.py.test_e09_t75_native_workflow import (
    NATIVE_JOBS,
    jobs,
    producer_boundary,
)
from tests.integration.py.test_e09_t75_sdk_consumer import ABI_PACKAGES, ROOT, consumer
from tests.system.py.test_e09_t75_native_execution import (
    assert_hosted_restore,
    hosted_context,
    hosted_restore,
    hosted_sample,
)


def lock_packages(path, environment, platform):
    doc = yaml.safe_load(path.read_text())
    aliases = {p['name']: p.get('subdir', p['name']) for p in doc.get('platforms', [])}
    rows = doc['environments'][environment]['packages']
    out = {}
    for key, packages in rows.items():
        if aliases.get(key, key) != platform:
            continue
        for package in packages:
            if 'conda' not in package:
                continue
            filename = (
                package['conda'].rsplit('/', 1)[-1].removesuffix('.conda').removesuffix('.tar.bz2')
            )
            name, version, build = filename.rsplit('-', 2)
            out[name] = (version, build)
    return out


@pytest.mark.parametrize('platform', ['linux-64', 'osx-arm64'])
def test_f10_app_lock_consumes_the_same_independent_sdk_abi(platform):
    # Before: the sibling's live lock. After: the recorded independent producer lock,
    # regenerated only by tests/fixtures/e09_t75_sdk_abi/generate.py. CI has no sibling.
    producer = json.loads((ROOT / 'tests/fixtures/e09_t75_sdk_abi/producer-lock.json').read_text())
    assert producer['repo'] == 'enhantica/crysta' and producer['environment'] == 'cpp-ci', (
        ' F10 ABI reference must be the independent producer lock, never edi output'
    )
    sdk = {name: tuple(value) for name, value in producer['platforms'][platform].items()}
    app = lock_packages(ROOT / 'pixi.lock', 'app', platform)
    mismatch = {
        name: (sdk.get(name), app.get(name))
        for name in ABI_PACKAGES[platform]
        if sdk.get(name) != app.get(name) or name not in sdk
    }
    assert not mismatch, f' F10 actual app lock must consume the SDK ABI: {mismatch}'


@pytest.mark.parametrize('accident', ['worker', 'held-lock'])
def test_f13_direct_sdk_dependency_cannot_mutate_prefix_outside_writer_boundary(
    tmp_path, accident
):
    prefix = 'build/crysta-consumer-prefix'
    setup = f'mkdir -p {prefix}; echo previous-producer > {prefix}/sentinel\n'
    if accident == 'worker':
        setup += 'export PYTEST_XDIST_WORKER=gw0\n'
    else:
        setup += 'mkdir -p build/.core-build.lock.d\nexport EDI_CORE_BUILD_LOCK_WAIT_S=0\n'
    result, _ = consumer(tmp_path, command_override=setup + 'bash tools/ci/build-crysta.sh')
    sentinel = tmp_path / 'edi' / prefix / 'sentinel'
    assert sentinel.is_file(), (
        ' F13 worker and contending dependency must leave the active producer prefix intact'
    )
    assert result.returncode != 0, (
        ' F13 unauthorized prefix writers must refuse at the admission boundary'
    )


@pytest.mark.parametrize(
    'field', ['packages', 'schema', 'identity', 'source_tree', 'tested-bytes']
)
def test_f15_diagnostic_sdk_requires_independent_qualification(tmp_path, field):
    mutate = {
        'packages': "d['fingerprint']['packages']=[]",
        'schema': "d['schema']=0",
        'identity': "d['identity'] += '.dirty'",
        'source_tree': "d['source_tree']='unrecorded'",
        'tested-bytes': (
            "(p.parents[2]/'lib/libcrysta_core.a').write_bytes(b'changed after qualification')"
        ),
    }[field]
    command = (
        (
            "python3 - <<'INNER'\nimport json,os\nfrom pathlib import Path\np=Pat"
            "h(os.environ['CRYSTA_SDK_DIR'])/'share/crysta-sdk/manifest.json'\n"
            'd=json.loads(p.read_text())\n'
        )
        + mutate
        + '\np.write_text(json.dumps(d))\nINNER\nbash tools/ci/build-crysta.sh\n'
    )
    result, _ = consumer(tmp_path, command_override=command)
    assert result.returncode != 0, (
        f' F15 diagnostic SDK must refuse incomplete or stale {field} qualification'
    )


@pytest.mark.parametrize('accident', ['cache-cli', 'cache-tests', 'parent-member'])
def test_f15_native_reuse_proves_current_bytes_and_its_extraction_root(tmp_path, accident):
    context, steps = hosted_sample(tmp_path / 'matching', 'audit', 'linux-64')
    assert_hosted_restore(context, hosted_restore(context, steps))
    if accident == 'parent-member':
        context, steps = hosted_sample(tmp_path / 'changed', 'audit', 'linux-64', accident)
        result = hosted_restore(context, steps)
        assert result.returncode != 0 and 'outside build/ci' in result.stderr, (
            'F15 an archive member outside build/ci must be refused by name: ' + result.stderr
        )
        assert not (context.root / 'escaped.txt').exists(), (
            'F15 a refused archive cannot write outside its native tree'
        )
        return
    name = 'cli/easydiffraction' if accident == 'cache-cli' else 'core/edi_tests'
    (context.root / 'build/ci' / name).unlink()
    assert_hosted_restore(context, hosted_restore(context, steps))


def test_f15_native_pack_observes_the_actual_linked_dependency(tmp_path):
    job = jobs()[NATIVE_JOBS['linux-64']]
    (_, pack), (_, upload) = producer_boundary(job, checked=True)[1:]
    for linked in ('the pin', 'another commit'):
        home = tmp_path / linked.replace(' ', '-')
        home.mkdir()
        context = hosted_context(home, 'linux-64')
        if linked == 'another commit':
            (context.root / 'build/ci/.crysta-linked-sha').write_text('f' * 40 + '\n')
        result = subprocess.run(
            split(pack['run']),
            cwd=context.root,
            env=context.env,
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        packed = (context.root / upload['with']['path']).exists()
        if linked == 'the pin':
            assert result.returncode == 0 and packed, (
                'F15 a build linked to the pinned crysta must be packed: ' + result.stderr
            )
        else:
            assert result.returncode != 0 and 'linked crysta ' + 'f' * 40 in result.stderr, (
                'F15 a build linked to another crysta must be refused by name: ' + result.stderr
            )
            assert not packed, 'F15 a refused build leaves nothing to upload'
