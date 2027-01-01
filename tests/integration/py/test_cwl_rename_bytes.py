"""Rename regression pins: original TCH, continuous FCJ, unchanged build/platform bounds."""

import base64
import copy
import hashlib
import json
import platform
import shutil
from pathlib import Path

import edi as crysta
import numpy as np
import pytest

from tests.conftest import crysta_reference_prefix
from tests.fixtures.cwl_family import profiles
from tests.fixtures.cwl_family.regression_comparison import (
    compare,
    compare_pin,
    read_reference,
    rename_project,
    require_dispatch_reference,
    sdk_build_identity,
)
from tests.fixtures.cwl_family.windows_predecessor import no_windows_predecessor

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize(
    ('name', 'token'), [('tch', profiles.TOKENS[4]), ('fcj', profiles.TOKENS[5])]
)
def test_tch_rename_preserves_pre_change_regression_bytes(tmp_path, name, token, request):
    if platform.system() == 'Windows':
        reason = no_windows_predecessor(ROOT / 'tests/fixtures/cwl_family')
        request.node.user_properties.append(('rename_predecessor', reason))
        return
    record = read_reference(ROOT / 'tests/fixtures/cwl_family', platform.system())
    directory = rename_project(ROOT / 'tests/fixtures/cwl_family', tmp_path, name, token, record)
    project = crysta.Project.load(directory)
    project.analysis.calculate()
    actual = np.asarray(project.experiments[0].data.intensity_calc, dtype='<f8').tobytes()
    manifest = json.loads(
        (crysta_reference_prefix() / 'share/crysta-sdk/manifest.json').read_text()
    )
    assert (
        manifest['platform']
        == {'Linux': 'linux-64', 'Darwin': 'osx-arm64', 'Windows': 'win-64'}[platform.system()]
    ), 'The calculation and sealed native pin must name their actual SDK platform'
    native_build = sdk_build_identity(manifest)
    compare_pin(actual, record, name, platform.system(), native_build=native_build)
    project.analysis.calculate()
    repeated = np.asarray(project.experiments[0].data.intensity_calc, dtype='<f8').tobytes()
    compare(
        repeated,
        actual,
        platform.system(),
        platform.system(),
        native_build=native_build,
        reference_build=native_build,
    )


@pytest.mark.parametrize('native_platform', ['Darwin', 'Windows'])
def test_cross_platform_comparison_admits_only_the_declared_rounding_bound(native_platform):
    reference = np.array([-3.5, 0, 15], dtype='<f8')
    limit = np.maximum(5e-9 * np.abs(reference), 5e-10)
    compare(reference.tobytes(), reference.tobytes(), native_platform)
    inside = reference + limit * 0.5
    compare(inside.tobytes(), reference.tobytes(), native_platform)
    # The same OS with different sealed builds takes exactly the same bound of crysta's fit report.
    compare(
        inside.tobytes(),
        reference.tobytes(),
        native_platform,
        native_platform,
        native_build='current-sdk',
        reference_build='captured-sdk',
    )
    for unknown in (None, ''):
        with pytest.raises(AssertionError, match='identit'):
            compare(
                inside.tobytes(),
                reference.tobytes(),
                native_platform,
                native_platform,
                native_build='current-sdk',
                reference_build=unknown,
            )
    for bad in (np.nan, np.inf):
        invalid = inside.copy()
        invalid[0] = bad
        with pytest.raises(AssertionError, match='nonfinite'):
            compare(
                invalid.tobytes(),
                reference.tobytes(),
                native_platform,
                native_platform,
                native_build='current-sdk',
                reference_build='captured-sdk',
            )
    with pytest.raises(AssertionError, match='every reference sample'):
        compare(
            inside[:-1].tobytes(),
            reference.tobytes(),
            native_platform,
            native_platform,
            native_build='current-sdk',
            reference_build='captured-sdk',
        )
    for index in range(len(reference)):
        outside = reference.copy()
        outside[index] += 2 * limit[index]
        with pytest.raises(AssertionError, match='Cross-platform regression'):
            compare(outside.tobytes(), reference.tobytes(), native_platform)
        with pytest.raises(AssertionError, match='cross-build'):
            compare(
                outside.tobytes(),
                reference.tobytes(),
                native_platform,
                native_platform,
                native_build='current-sdk',
                reference_build='captured-sdk',
            )


@pytest.mark.parametrize('damage', ['low-bit', 'nonfinite', 'missing-sample'])
def test_native_reference_and_sample_population_cannot_be_weakened(damage):
    manifest = {
        'source_sha': 'a' * 40,
        'tested': {'sha256': {'lib/libcrysta_core.a': 'b' * 64}},
    }
    assert sdk_build_identity(manifest) == 'a' * 40 + ':' + 'b' * 64, (
        'Build identity includes both SDK source and the tested archive bytes'
    )
    if damage == 'low-bit':
        manifest['source_sha'] = ''
    else:
        manifest['tested']['sha256']['lib/libcrysta_core.a'] = (
            '' if damage == 'nonfinite' else 'z' * 64
        )
    with pytest.raises(AssertionError, match='SDK'):
        sdk_build_identity(manifest)
    reference = np.array([-3.5, 0, 15], dtype='<f8')
    actual = reference.copy()
    if damage == 'low-bit':
        actual[0] = np.nextafter(actual[0], np.inf)
    elif damage in {'nonfinite', 'bound', 'bytes'}:
        actual[1] = np.nan
    else:
        actual = actual[:-1]
    with pytest.raises(AssertionError):
        compare(
            actual.tobytes(),
            reference.tobytes(),
            'Linux',
            'Linux',
            native_build='same-sdk',
            reference_build='same-sdk',
        )


@pytest.mark.parametrize('name', ['tch', 'fcj'])
def test_darwin_branch_uses_the_retained_pre_change_capture(tmp_path, name):
    # A synthetic selector control, never a numerical expectation for the engine.
    linux = json.loads((ROOT / 'tests/fixtures/cwl_family/tch-regression-Linux.json').read_text())
    (tmp_path / 'tch-regression-Linux.json').write_text(json.dumps(linux))
    with pytest.raises(AssertionError, match='own pre-change platform reference'):
        read_reference(tmp_path, 'Darwin')
    darwin = dict(linux, platform='Darwin', pins=dict(linux['pins']))
    native = np.frombuffer(base64.b64decode(linux['pins'][name]), dtype='<f8').copy()
    native[0] = np.nextafter(native[0], np.inf)
    darwin['pins'][name] = base64.b64encode(native.tobytes()).decode()
    (tmp_path / 'tch-regression-Darwin.json').write_text(json.dumps(darwin))
    selected = read_reference(tmp_path, 'Darwin')
    assert selected['pins'][name] == darwin['pins'][name], (
        'Darwin selects its native byte reference instead of substituting Linux samples'
    )
    compare_pin(native.tobytes(), selected, name, 'Darwin')
    with pytest.raises(AssertionError, match='bytes exactly'):
        compare_pin(base64.b64decode(linux['pins'][name]), selected, name, 'Darwin')


@pytest.mark.parametrize('damage', ['sample', 'width'])
def test_native_capture_inputs_cannot_change_under_the_same_reference(tmp_path, damage):
    # Independently sealed input bytes, a selector control rather than an engine output oracle.
    inputs = tmp_path / 'references'
    shutil.copytree(ROOT / 'tests/fixtures/cwl_family/rename_inputs', inputs / 'rename_inputs')
    hashes = {
        p.relative_to(inputs / 'rename_inputs').as_posix(): hashlib.sha256(
            p.read_bytes()
        ).hexdigest()
        for p in sorted((inputs / 'rename_inputs').rglob('*.edi'))
    }
    record = {'platform': 'Darwin', 'input_sha256': hashes}
    rename_project(inputs, tmp_path / 'valid', 'tch', profiles.TOKENS[4], record)
    path = inputs / 'rename_inputs/tch/experiments/bank.edi'
    text = path.read_text()
    text = (
        text.replace('_peak.broad_gauss_w 0.085', '_peak.broad_gauss_w 0.086')
        if damage == 'width'
        else text.replace(' 0 1\n', ' 0 2\n', 1)
    )
    assert text != path.read_text(), (
        'Every input-seal escape must actually change its independent vehicle'
    )
    path.write_text(text)
    with pytest.raises(AssertionError, match='identical serialized'):
        rename_project(inputs, tmp_path / 'damaged', 'tch', profiles.TOKENS[4], record)


@pytest.mark.parametrize(
    'damage',
    [
        'platform',
        'source',
        'production-object',
        'sdk',
        'input',
        'historical',
        'population',
        'nonfinite',
        'bound',
        'bytes',
        'move',
    ],
)
def test_c22_t26_dispatch_pin_adaptation_retains_native_identity_and_value_bound(damage):
    home = ROOT / 'tests/fixtures/cwl_family'
    historical = json.loads((home / 'tch-regression-Linux.json').read_text())
    original = json.loads((home / 'tch-dispatch-Linux.json').read_text())
    require_dispatch_reference(original, historical, home, 'Linux')
    altered = copy.deepcopy(original)
    if damage == 'platform':
        altered['platform'] = 'Darwin'
    elif damage == 'source':
        altered['engine_source'] = '0' * 40
    elif damage == 'production-object':
        altered['source_objects']['src'] = '0' * 40
    elif damage == 'sdk':
        altered['sdk_manifest']['platform'] = 'osx-arm64'
    elif damage == 'input':
        altered['input_sha256'][next(iter(altered['input_sha256']))] = '0' * 64
    elif damage == 'historical':
        altered['historical_sha256'] = '0' * 64
    elif damage == 'population':
        altered['pins'].pop('fcj')
    elif damage in {'nonfinite', 'bound', 'bytes'}:
        values = np.frombuffer(base64.b64decode(altered['pins']['tch']), dtype='<f8').copy()
        values[0] = (
            np.nan
            if damage == 'nonfinite'
            else (values[0] + 1 if damage == 'bound' else np.nextafter(values[0], np.inf))
        )
        altered['pins']['tch'] = base64.b64encode(values.tobytes()).decode()
    else:
        altered['moves']['tch']['normwise'] = 1
    with pytest.raises(AssertionError):
        require_dispatch_reference(altered, historical, home, 'Linux')


@pytest.mark.parametrize('field', ['pin', 'platform', 'engine_source', 'cause', 'input_sha256'])
def test_fcj_model_retake_cannot_escape_its_sealed_values_or_cause(field, request):
    if platform.system() == 'Windows':
        reason = no_windows_predecessor(ROOT / 'tests/fixtures/cwl_family')
        request.node.user_properties.append(('rename_predecessor', reason))
        return
    record = read_reference(ROOT / 'tests/fixtures/cwl_family', platform.system())
    altered = copy.deepcopy(record)
    altered['fcj_reference'][field] = 'unreviewed replacement'
    actual = base64.b64decode(record['fcj_reference']['pin'], validate=True)
    with pytest.raises(AssertionError, match='sealed values and complete provenance'):
        compare_pin(actual, altered, 'fcj', platform.system())


@pytest.mark.parametrize('damage', ['unchanged', 'source', 'failure', 'reference'])
def test_windows_absence_requires_its_actual_build_failure_and_no_reference(tmp_path, damage):
    home = ROOT / 'tests/fixtures/cwl_family'
    record = json.loads((home / 'windows-predecessor.json').read_text())
    if damage == 'source':
        record['engine_source'] = 'a' * 40
    elif damage == 'failure':
        record['diagnostic'] = 'an unrelated build failure'
    elif damage == 'reference':
        (tmp_path / 'tch-regression-Windows.json').write_text('{}')
    (tmp_path / 'windows-predecessor.json').write_text(json.dumps(record))
    if damage == 'unchanged':
        reason = no_windows_predecessor(tmp_path)
        assert 'No Windows predecessor exists' in reason and '43692035939' in reason, (
            'Every Windows case states the absent predecessor and cites its actual build'
        )
    else:
        with pytest.raises(AssertionError, match='Windows'):
            no_windows_predecessor(tmp_path)
