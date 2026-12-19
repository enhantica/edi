"""Catalogue patterns from the frozen pre-change CLI and engine."""

import json

import pytest

from tests.fixtures.catalogue_calculation.replay import PINS, calculate, entries

PATTERNS = json.loads(PINS.read_text(encoding='utf-8'))['patterns']


def test_frozen_calculations_cover_the_executing_catalogue():
    assert set(PATTERNS) == set(entries()), (
        'Every executing catalogue project, including offline projects, needs a frozen pattern'
    )


@pytest.mark.parametrize('name', entries())
def test_cli_calculates_the_frozen_pattern(name):
    assert calculate(name) == PATTERNS[name], (
        f'{name}: all calculated banks and the CLI checksum must match the pre-change engine'
    )
