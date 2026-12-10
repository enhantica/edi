"""Calc replaces its generated loop and preserves authored CIF content."""

import re
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.constraint_expressions.project import materialize

ROOT = Path(__file__).resolve().parents[3]
MARKER = b'# --- calculated series (crysta calc; regenerated on every run) ---'
HEADER = (MARKER, b'loop_', b'_data_calc.point_id', b'_data_calc.x', b'_data_calc.intensity_calc')
NUMBER = rb'[-+]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][-+]?[0-9]+)?'
GENERATED = re.compile(
    rb'^'
    + rb'\r?\n'.join(map(re.escape, HEADER))
    + rb'\r?\n(?P<rows>(?:[0-9]+[ \t]+'
    + NUMBER
    + rb'[ \t]+'
    + NUMBER
    + rb'\r?\n)+)',
    re.MULTILINE,
)
BANK = re.compile(rb'^[ \t]*data_([a-z0-9_]+)[ \t]*\r?$', re.IGNORECASE | re.MULTILINE)


def _command(project):
    return [sys.executable, '-m', 'edi', 'calc', str(project)]


def _bank(project, header, label, offset, *, authored):
    axis = list(range(20 + offset, 101 + offset, 2))
    materialize(project, observations=[(x, 100 + x) for x in axis])
    model = (project / 'experiments/bank.edi').read_bytes().split(b'\n', 1)[1]
    result = [header, b'_edi.dataset_id measured', model.rstrip(b'\n'), *HEADER]
    result.extend(f'{index} {x} -456789'.encode() for index, x in enumerate(axis, 1))
    if authored:
        result.extend([
            b'# Note and annotations supplied by the experiment author.',
            b"_user_note.label 'checked " + label + b"'",
            b'loop_',
            b'_user_annotation.id',
            b'_user_annotation.text',
            b"1 'first " + label + b"'",
            b"2 'second " + label + b"'",
        ])
    return b'\n'.join(result) + b'\n', axis


@pytest.mark.parametrize(
    ('headers', 'eol', 'authored'),
    [
        pytest.param((b'data_bank_a', b'data_bank_b'), b'\n', False, id='canonical-control'),
        pytest.param((b'data_bank_a',), b'\n', True, id='single-with-authored-suffix'),
        pytest.param(
            (b'data_bank_a', b'data_bank_b'), b'\n', True, id='grouped-with-authored-suffix'
        ),
        pytest.param((b'  data_bank_a', b'data_bank_b'), b'\n', True, id='indented-first-header'),
        pytest.param((b'data_bank_a', b'DATA_bank_b'), b'\n', True, id='uppercase-second-header'),
        pytest.param((b'data_bank_a', b'data_bank_b'), b'\r\n', False, id='crlf-generated-loop'),
    ],
)
def test_calc_replaces_only_the_generated_loop(tmp_path, headers, eol, authored):
    project = tmp_path / 'project'
    banks = [
        _bank(project, header, label, offset, authored=authored)
        for header, label, offset in zip(headers, (b'bank_a', b'bank_b'), (0, 1), strict=False)
    ]
    original = b'\n'.join(body for body, _ in banks).replace(b'\n', eol)
    path = project / 'experiments/bank.edi'
    path.write_bytes(original)

    first = None
    for _ in range(2):
        result = subprocess.run(
            _command(project),
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        assert result.returncode == 0, (
            'calc must write every bank the project reader accepts: ' + result.stderr
        )
        actual = path.read_bytes()
        assert actual.count(b'_data_calc.intensity_calc') == len(banks), (
            'Each bank must have one generated loop after a CRLF input or repeated calc'
        )
        assert GENERATED.sub(b'', actual) == GENERATED.sub(b'', original), (
            'Replacement must preserve authored items, loops, bank headers and line endings'
        )
        starts = [match.start() for match in BANK.finditer(actual)]
        assert len(starts) == len(banks), 'Every original bank header must still delimit a bank'
        ends = [*starts[1:], len(actual)]
        for start, end, (_, axis) in zip(starts, ends, banks, strict=True):
            loops = list(GENERATED.finditer(actual[start:end]))
            assert len(loops) == 1, 'The replacement loop must stay attached to its own bank'
            points = [row.split() for row in loops[0]['rows'].splitlines()]
            assert [(int(i), float(x)) for i, x, _ in points] == list(enumerate(axis, 1)), (
                'Each replacement must contain the point IDs and measured grid of that bank'
            )
            assert all(float(y) >= 0 for _, _, y in points), (
                'calc must replace the negative sentinel with a physical calculated intensity'
            )
        if first is not None:
            assert actual == first, (
                'Repeated calc on unchanged inputs must keep the bank file byte-identical'
            )
        first = actual
