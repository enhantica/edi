"""Keep the hand-background D20 reference separate from the automatic rerun."""

import hashlib
import subprocess
from pathlib import Path

from tests.fixtures.metadata_transition import fast_descent_pins
from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent
ROOT = HERE.parents[2]
CASE = 'docs/user/cli/pd-neut-cwl_cosio-d20_2k'
DOCUMENT = f'{CASE}/expected.json'
EXPERIMENT = f'{CASE}/project/experiments/d20.edi'
BEFORE = '3128980b8c228944e6da3dc170ccf2cfa5da6c8e'
AFTER = '5f1f36bf'
FILES = {
    DOCUMENT: (
        'd20-manual-expected.json',
        'c25181322f98ce89f461d9d7ba100a6850c50d80fd33c982d31012c622c9e932',
        '86692a48e1af9f23d4928d9f5e36a66a55fa44b0691d63006cad600e47c19eeb',
    ),
    EXPERIMENT: (
        'd20-manual-experiment.edi',
        '50e40518f4864b3e310c0b76de5d43d5f48af1a8b89191a6f03cfd9ab87e280d',
        '2eeed51ae5edf75c2ec571c710970674098f723c1b804a3f8cb51a944988da77',
    ),
}


def previous_bytes(name, data):
    """Project only a complete automatic-background input onto its exact predecessor."""
    name = repository_key(name)
    if name == DOCUMENT:
        data = fast_descent_pins.previous_bytes(name, data)
    row = FILES.get(name)
    if row is None:
        return data
    archive, before, after = row
    if hashlib.sha256(data).hexdigest() != after:
        return data
    original = (HERE / archive).read_bytes()
    assert hashlib.sha256(original).hexdigest() == before, (
        'The manual-background fixture retains the exact committed predecessor bytes'
    )
    return original


def previous_content(data):
    return previous_bytes(EXPERIMENT, data)


def generate():
    for name, (archive, before_hash, after_hash) in FILES.items():
        before, after = (
            subprocess.check_output(['git', 'show', f'{rev}:{name}'], cwd=ROOT)
            for rev in (BEFORE, AFTER)
        )
        assert hashlib.sha256(before).hexdigest() == before_hash
        assert hashlib.sha256(after).hexdigest() == after_hash
        if name == EXPERIMENT:
            token = b'_background_estimate.mode auto\n'
            assert after.count(token) == 1 and after.replace(token, b'', 1) == before
        (HERE / archive).write_bytes(before)


if __name__ == '__main__':
    generate()
