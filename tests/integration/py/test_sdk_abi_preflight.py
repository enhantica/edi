"""ABI checks precede cold bootstrap and also gate warm SDK publication."""

from __future__ import annotations

import importlib.util
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]
PACKAGES = {
    'linux-64': (
        'gcc_impl_linux-64',
        'gxx_impl_linux-64',
        'libgcc',
        'libgcc-devel_linux-64',
        'libstdcxx',
        'libstdcxx-devel_linux-64',
        'libgomp',
        'sysroot_linux-64',
        'eigen',
        'sleef',
    ),
    'osx-arm64': (
        'clang_impl_osx-arm64',
        'clangxx_impl_osx-arm64',
        'libcxx',
        'libcxx-devel',
        'llvm-openmp',
        'eigen',
        'sleef',
    ),
    'win-64': ('vs2022_win-64', 'vc14_runtime', 'vcomp14', 'eigen'),
}
COORDINATES = [(platform, name) for platform, names in PACKAGES.items() for name in names]
WINDOWS_LOCKED = {
    'vs2022_win-64': ('19.44.35207', 'ha74f236_42'),
    'vc14_runtime': ('14.51.36247', 'habf1de7_42'),
    'vcomp14': ('14.51.36247', 'habf1de7_42'),
    'eigen': ('3.4.0', 'h5112557_2'),
}


@pytest.fixture
def reader():
    path = Path(os.environ.get('EDI_SDK_READER_CONTRACT_TOOL', ROOT / 'tools/ci/crysta_sdk.py'))
    spec = importlib.util.spec_from_file_location('sdk_preflight_reader', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def locked(platform):
    return dict.fromkeys(PACKAGES[platform], ('1.2.3', 'independent_7'))


def write_lock(path, platform, environments):
    lines = [
        'version: 7',
        'platforms:',
        '- name: selected',
        f'  subdir: {platform}',
        'environments:',
    ]
    for environment, packages in environments.items():
        lines.extend([f'  {environment}:', '    packages:', '      selected:'])
        for name, (version, build) in packages.items():
            lines.append(
                f'      - conda: https://conda.anaconda.org/conda-forge/{platform}/'
                f'{name}-{version}-{build}.conda'
            )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('\n'.join([*lines, 'packages: []', '']))
    return path


def arguments(source, consumer, platform, environment='default'):
    return [
        'preflight',
        '--source-lock',
        str(source),
        '--platform',
        platform,
        '--lockfile',
        str(consumer),
        '--environment',
        environment,
    ]


@pytest.mark.parametrize('platform', PACKAGES)
def test_preflight_accepts_exact_required_tuples_in_the_selected_environments(
    reader, tmp_path, platform
):
    packages = locked(platform)
    source = write_lock(tmp_path / 'producer.lock', platform, {'cpp-ci': packages, 'default': {}})
    consumer = write_lock(tmp_path / 'consumer.lock', platform, {'app': packages, 'default': {}})
    assert reader.main(arguments(source, consumer, platform, 'app')) == 0, (
        'Cold SDK admission must compare cpp-ci with the explicitly selected consumer environment'
    )


@pytest.mark.parametrize(('platform', 'name'), COORDINATES)
@pytest.mark.parametrize('side', ['producer', 'consumer'])
@pytest.mark.parametrize('defect', ['missing', 'version', 'build'])
def test_preflight_refuses_each_missing_or_unequal_abi_operand(
    reader, tmp_path, capsys, platform, name, side, defect
):
    producer, consumer = locked(platform), locked(platform)
    selected = producer if side == 'producer' else consumer
    if defect == 'missing':
        del selected[name]
    elif defect == 'version':
        selected[name] = ('9.8.7', selected[name][1])
    else:
        selected[name] = (selected[name][0], 'different_8')
    source = write_lock(tmp_path / 'producer.lock', platform, {'cpp-ci': producer})
    target = write_lock(tmp_path / 'consumer.lock', platform, {'default': consumer})
    assert reader.main(arguments(source, target, platform)) == 1, (
        'All required compiler, runtime, OpenMP, sysroot and numerical tuples must match exactly'
    )
    error = capsys.readouterr().err
    assert 'REFUSED' in error, 'An incompatible cold SDK must stop with a typed refusal'
    assert name in error, 'The early ABI refusal must identify the incompatible or missing package'


@pytest.mark.parametrize(('platform', 'name'), COORDINATES)
def test_preflight_refuses_a_required_package_missing_from_both_sides(
    reader, tmp_path, platform, name
):
    packages = locked(platform)
    del packages[name]
    source = write_lock(tmp_path / 'producer.lock', platform, {'cpp-ci': packages})
    consumer = write_lock(tmp_path / 'consumer.lock', platform, {'default': packages})
    assert reader.main(arguments(source, consumer, platform)) == 1, (
        'Two equal missing operands cannot prove the required compiler/runtime ABI inventory'
    )


def test_actual_windows_compiler_build_39_refuses_installer_42_and_aligned_42_passes(
    reader, tmp_path, capsys
):
    consumer = ROOT / 'tools/installer/pixi.lock'
    assert {
        name: reader.lock_packages('default', 'win-64', consumer)[name] for name in WINDOWS_LOCKED
    } == WINDOWS_LOCKED, (
        'The regression witness binds the actual installer compiler/CRT/OpenMP/Eigen lock tuples'
    )
    old = dict(WINDOWS_LOCKED)
    old['vs2022_win-64'] = ('19.44.35207', 'ha74f236_39')
    source = write_lock(tmp_path / 'producer.lock', 'win-64', {'cpp-ci': old})
    assert reader.main(arguments(source, consumer, 'win-64')) == 1, (
        'The observed compiler build39 versus installer build42 must refuse before compilation'
    )
    error = capsys.readouterr().err
    assert 'ha74f236_39' in error, 'The refusal must expose the actual old producer build'
    assert 'ha74f236_42' in error, 'The refusal must expose the actual required consumer build'
    write_lock(source, 'win-64', {'cpp-ci': WINDOWS_LOCKED})
    assert reader.main(arguments(source, consumer, 'win-64')) == 0, (
        'The aligned exact Windows compiler build42 admits the existing runtime ABI family'
    )


@pytest.mark.parametrize('side', ['producer', 'consumer'])
@pytest.mark.parametrize(
    'defect', ['missing-file', 'empty', 'malformed', 'wrong-environment', 'wrong-platform']
)
def test_preflight_refuses_unavailable_or_unresolvable_lock_inputs(
    reader, tmp_path, side, defect, capsys
):
    platform = 'linux-64'
    source = write_lock(tmp_path / 'producer.lock', platform, {'cpp-ci': locked(platform)})
    consumer = write_lock(tmp_path / 'consumer.lock', platform, {'default': locked(platform)})
    selected = source if side == 'producer' else consumer
    if defect == 'missing-file':
        selected.unlink()
    elif defect in {'empty', 'malformed'}:
        selected.write_text('' if defect == 'empty' else 'not a lock document\n')
    else:
        write_lock(
            selected,
            'win-64' if defect == 'wrong-platform' else platform,
            {
                ('cpp-ci' if side == 'producer' else 'default')
                if defect == 'wrong-platform'
                else 'unselected': locked(platform)
            },
        )
    assert reader.main(arguments(source, consumer, platform)) == 1, (
        'Missing, malformed or unresolvable lock inputs must refuse before any compiler bootstrap'
    )
    assert 'REFUSED' in capsys.readouterr().err, (
        'Bad lock input must retain the concise refusal boundary'
    )


@pytest.mark.parametrize('environment', ['', 'absent', '../default', ' default'])
def test_preflight_cannot_fall_back_from_an_invalid_explicit_environment(
    reader, tmp_path, environment
):
    platform = 'linux-64'
    source = write_lock(tmp_path / 'producer.lock', platform, {'cpp-ci': locked(platform)})
    consumer = write_lock(tmp_path / 'consumer.lock', platform, {'default': locked(platform)})
    assert reader.main(arguments(source, consumer, platform, environment)) == 1, (
        'An explicit invalid consumer environment cannot silently select default ABI packages'
    )


@pytest.mark.parametrize('platform', ['linux', 'win-32', 'osx-64', ''])
def test_preflight_cli_refuses_unsupported_platform_before_opening_locks(reader, platform):
    with pytest.raises(SystemExit, match='2'):
        reader.main(arguments(Path('missing-producer'), Path('missing-consumer'), platform))


def test_workflow_preflight_orders_cold_build_and_rejects_reordered_or_warm_admission():
    job = yaml.safe_load((ROOT / '.github/workflows/crysta-archives.yml').read_text())['jobs'][
        'resolve'
    ]
    steps = job['steps']
    check = next(step for step in steps if 'crysta_archives.py take' in step.get('run', ''))
    assert not check.get('if') and not check.get('continue-on-error'), (
        'The release qualification must be checked before either a warm or cold edi consumer'
    )
    for step in steps:
        if step.get('uses', '').startswith('actions/upload-artifact@'):
            assert steps.index(check) < steps.index(step), 'Every upload follows the release check'


LOCK_CASES = {
    'installer': ('tools/installer/pixi.lock', 'default'),
    'root': ('pixi.lock', 'default'),
    'app': ('pixi.lock', 'app'),
}


def prepare_abi_case(root, platform, defect):
    (root / 'tools/ci').mkdir(parents=True)
    shutil.copy2(ROOT / 'tools/ci/crysta_sdk.py', root / 'tools/ci/crysta_sdk.py')
    source = write_lock(root / 'runner/crysta/pixi.lock', platform, {'cpp-ci': locked(platform)})
    locks = {}
    for name, (path, environment) in LOCK_CASES.items():
        packages = locked(platform)
        if name == defect:
            packages[PACKAGES[platform][0]] = ('9.8.7', 'wrong_9')
        locks.setdefault(path, {})[environment] = packages
    for path, environments in locks.items():
        write_lock(root / path, platform, environments)
    return source


@pytest.mark.parametrize('platform', PACKAGES)
@pytest.mark.parametrize('defect', [None, *LOCK_CASES])
def test_actual_preflight_step_checks_installer_and_only_supported_root_environments(
    reader, tmp_path, platform, defect
):
    source = prepare_abi_case(tmp_path, platform, defect)
    checks = list(LOCK_CASES.values())
    statuses = {
        (file, environment): reader.main(arguments(source, tmp_path / file, platform, environment))
        for file, environment in checks
    }
    assert bool(any(statuses.values())) is bool(defect), (
        'The ABI preflight fails when a declared installer or root lock tuple differs'
    )


@pytest.mark.parametrize('platform', ['', 'platform-from-environment'])
def test_preflight_missing_matrix_identity_refuses_before_any_python_call(tmp_path, platform):
    command = [
        sys.executable,
        str(ROOT / 'tools/ci/crysta_sdk.py'),
        'preflight',
        '--source-lock',
        str(tmp_path / 'unused.lock'),
        '--platform',
        platform,
        '--lockfile',
        str(tmp_path / 'unused-consumer.lock'),
        '--environment',
        'default',
    ]
    result = subprocess.run(command, capture_output=True, text=True, timeout=5, check=False)
    assert result.returncode and 'invalid choice' in result.stderr, (
        'The shared CLI refuses an absent or foreign matrix identity before reading locks'
    )
