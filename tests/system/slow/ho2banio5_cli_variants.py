# SPDX-License-Identifier: BSD-3-Clause
"""Check the D1B magnetic fit against its published CLI references."""

import pytest

from tests.system.py.test_c34_t24_cli_variants import SLOW_PROJECT, VARIANTS, check_pinned_variant


@pytest.mark.parametrize(
    ('project_id', 'variant_index'),
    [variant for variant in VARIANTS if variant[0] == SLOW_PROJECT],
)
def test_d1b_magnetic_fit_reproduces_its_pins(tmp_path, project_id, variant_index):
    check_pinned_variant(tmp_path, project_id, variant_index)
