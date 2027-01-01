"""Retain complete committed pin bytes across the documented release retake."""

import functools
import hashlib
import json
import subprocess
import zipfile
from decimal import Decimal
from pathlib import Path

from tests.fixtures.experiment_blocks import historical_pin_bytes
from tests.fixtures.metadata_transition import example_starts
from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent
ROOT = HERE.resolve().parents[2]
REVISION = 'ec587609746b50823c048463f353b1767cbfa5f9'
LATER_INPUT_CASE = 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/expected.json'
ITERATION_CASE = 'docs/user/cli/pd-neut-tof_ncaf-wish-3bank_start-5/expected.json'
BEER_CASE = 'docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/expected.json'
BEER_REVISION = 'f1f8cd3e86a96e718cfe795c10f4daaf64d05b09'

# The complete 26.19 pin documents before crysta weighted datasets by ratio.
JOINT_WEIGHT_PINS = {
    'pd-neut-xray-cwl_pbso4-d1a-lab': (
        2,
        ('1.957668856', '4.663834173'),
        '3c7c4564b667c2ced0ee0a66d85ef582c2213632bd691ff4c100cc8b6faa4c19',
    ),
    'pd-neut-tof_ferrite-austenite-beer': (
        2,
        ('6.891212546',),
        'f0eac2a0b676de3efd608dd47818622730e1c4d59783806ff553a0f8f09fe67d',
    ),
    'pd-neut-tof_ferrite-austenite-beer_joint': (
        2,
        ('6.926577942',),
        'febf8000b815f865d3ab1acd371fcee31efc1943fe8cd6c8d4d60eb405976c4f',
    ),
    'pd-neut-tof_ho2bacuo5-wish': (
        4,
        ('5.732052006',),
        '125167e351db33aa1fe492991ae41a1e4b3989745e9c63fb5e6d923fef986d0d',
    ),
}


# The exact pre-grouping documents at 7ea4f0330^ and 3ebb00f78^.
BEER_PRE_GROUPING = {
    'pd-neut-tof_ferrite-austenite-beer': (
        '8c46d1b83e990157b52c4e41a7b089e55ac1248bca34e94ad998aeedff96ce6f'
    ),
    'pd-neut-tof_ferrite-austenite-beer_joint': (
        '9aad1bc1e560c1521fe1ab12a30ad9052bff00bb83b6583304ad09763ba30731'
    ),
}


def before_joint_weight_normalization(name, data):
    """Undo only the exact metric changes of crysta's dataset weights by ratio."""
    path = Path(repository_key(name))
    if len(path.parts) != 5 or path.parts[:3] != ('docs', 'user', 'cli'):
        return data
    if path.name != 'expected.json':
        return data
    change = JOINT_WEIGHT_PINS.get(path.parent.name)
    if change is None:
        return data
    factor, old_values, digest = change
    data = example_starts.previous_bytes(path, data)
    prior = data
    for old in old_values:
        current = f'"value": {Decimal(old) * factor},'.encode()
        if prior.count(current) != 1:
            return data
        prior = prior.replace(current, f'"value": {old},'.encode(), 1)
    prior_digest = hashlib.sha256(prior).hexdigest()
    pre_grouping = BEER_PRE_GROUPING.get(path.parent.name)
    if pre_grouping is not None and prior_digest == digest:
        prior = historical_pin_bytes(path, prior)
        prior_digest = hashlib.sha256(prior).hexdigest()
    assert prior_digest == (pre_grouping or digest), (
        'The weight-normalization projection must recover every committed source byte'
    )
    return prior


def references(value, trail=()):
    """Independent-reference subtrees remain exact, including their tolerances."""
    if isinstance(value, list):
        return {
            key: item
            for index, child in enumerate(value)
            for key, item in references(child, (*trail, index)).items()
        }
    if not isinstance(value, dict):
        return {}
    if value.get('kind') == 'reference':
        return {trail: value}
    return {
        key: item
        for name, child in value.items()
        for key, item in references(child, (*trail, name)).items()
    }


def validate(before, after, name):
    """Keep all physical references; admit one source-documented iteration retag."""
    old = references(before)
    new = references(after)
    if name == ITERATION_CASE:
        key = ('edi', 'quantities', 'iterations')
        assert old.pop(key) == {
            'value': 7.0,
            'kind': 'reference',
            'tol_abs': 0.0,
            'tol_rel': None,
        }
        assert after['edi']['quantities']['iterations'] == {
            'value': 4.0,
            'kind': 'regression-pin',
            'tol_abs': 0.0,
            'tol_rel': None,
        }
        assert before['source']['engine'] == after['source']['engine'] == 'crysta'
        assert before['edi']['source'] == after['edi']['source']
        assert 'crysta CLI' in before['edi']['source']
    assert old == new, 'The release source projection must retain every physical reference'


def validate_beer_retake(before, after):
    original = b'      "value": 6.925333048,\n'
    updated = b'      "value": 6.926577942,\n'
    assert json.loads(before)['quantities']['reduced_chi_square']['kind'] == 'regression-pin', (
        'The matched BEER mask retake cannot change an independent reference'
    )
    assert before.count(original) == 1 and before.replace(original, updated, 1) == after, (
        'The matched BEER mask retake changes only its reduced chi-square regression pin'
    )


@functools.cache
def rows():
    manifest = json.loads((HERE / 'release-pins.json').read_text())
    assert manifest['source_commit'] == REVISION
    return manifest['files']


def before_beer_retake(name, data):
    if repository_key(name) != BEER_CASE:
        return data
    row = rows()[BEER_CASE]
    retake = row['later_retake']
    if hashlib.sha256(data).hexdigest() != retake['after_sha256']:
        return data
    assert retake['source_commit'] == BEER_REVISION, (
        'Only the committed BEER mask retake can extend this source archive'
    )
    with zipfile.ZipFile(HERE / 'release-pins.zip') as archive:
        prior = archive.read(row['after_sha256'])
    assert hashlib.sha256(prior).hexdigest() == row['after_sha256'], (
        'The BEER mask retake must lead back to the exact archived release pin'
    )
    validate_beer_retake(prior, data)
    return prior


def previous_bytes(name, data):
    """Reverse only complete source-qualified before/after documents."""
    name = repository_key(name)
    data = before_joint_weight_normalization(name, data)
    row = rows().get(name)
    if row is None:
        return data
    data = before_beer_retake(name, data)
    digest = hashlib.sha256(data).hexdigest()
    if digest == row['before_sha256']:
        return data
    assert digest == row['after_sha256'], 'A release pin must retain every committed source byte'
    with zipfile.ZipFile(HERE / 'release-pins.zip') as archive:
        before = archive.read(row['before_sha256'])
    assert hashlib.sha256(before).hexdigest() == row['before_sha256']
    validate(json.loads(before), json.loads(data), name)
    return before


def generate():
    """Archive existing Git source only; never run a fit or rewrite an expectation."""
    names = subprocess.check_output(
        [
            'git',
            'diff-tree',
            '--no-commit-id',
            '--name-only',
            '-r',
            REVISION,
            '--',
            'docs/user/cli/**/expected.json',
        ],
        cwd=ROOT,
        text=True,
    ).splitlines()
    manifest = {}
    content = {}
    for name in names:
        if name == LATER_INPUT_CASE:
            continue
        before, after = (
            subprocess.check_output(['git', 'show', revision + ':' + name], cwd=ROOT)
            for revision in (REVISION + '^', REVISION)
        )
        validate(json.loads(before), json.loads(after), name)
        left, right = (hashlib.sha256(data).hexdigest() for data in (before, after))
        manifest[name] = {'before_sha256': left, 'after_sha256': right}
        content[left] = before
        content[right] = after

    beer_before, beer_after = (
        subprocess.check_output(['git', 'show', revision + ':' + BEER_CASE], cwd=ROOT)
        for revision in (BEER_REVISION + '^1', BEER_REVISION)
    )
    beer_row = manifest[BEER_CASE]
    assert beer_before == content[beer_row['after_sha256']], (
        'The BEER mask retake starts at the complete archived release document'
    )
    validate_beer_retake(beer_before, beer_after)
    beer_digest = hashlib.sha256(beer_after).hexdigest()
    beer_row['later_retake'] = {'source_commit': BEER_REVISION, 'after_sha256': beer_digest}

    with zipfile.ZipFile(HERE / 'release-pins.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
        for digest, data in sorted(content.items()):
            info = zipfile.ZipInfo(digest, (2026, 11, 11, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, data)
    (HERE / 'release-pins.json').write_text(
        json.dumps(
            {
                'claim': (
                    'Complete committed regression-retake source bytes; '
                    'no new fit or correctness claim'
                ),
                'source_commit': REVISION,
                'files': manifest,
            },
            indent=2,
        )
        + '\n'
    )


if __name__ == '__main__':
    generate()
