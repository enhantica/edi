"""A test compares the program's own output on its subject, and still sees every error."""

import pytest

from tests.conftest import output_about

CALCULATOR = 'Warning: unsupported _calculator.type "cryspy" - using crysta\n'
OTHER = (
    'Warning: analysis/analysis.edi holds items edi does not read '
    '(_sequential_fit.max_workers in line 22), which a save does not keep\n'
)


def test_a_warning_on_another_subject_is_left_out():
    assert output_about(OTHER + CALCULATOR, '_calculator.type') == CALCULATOR, (
        'Only the warning on the calculator is left to compare'
    )
    assert not output_about(OTHER), 'Without a subject every warning is left out'


@pytest.mark.parametrize(
    'line',
    [
        'edi fit: bad input\n',
        'Traceback (most recent call last):\n',
        'terminate called after throwing an instance\n',
        'edi fit: warning: Fe in fe: B = -0.5(1)\n',
        'Warning:\n',
        '\n',
    ],
    ids=['error', 'traceback', 'crash', 'fit-warning', 'bare-word', 'empty-line'],
)
def test_any_other_line_is_kept(line):
    assert output_about(OTHER + line, '_calculator.type') == line, (
        'An error or a line that is no warning of the program is never left out'
    )


def test_a_second_warning_on_the_subject_is_kept():
    assert output_about(CALCULATOR * 2, '_calculator.type') == CALCULATOR * 2, (
        'A warning given twice is still seen twice'
    )
