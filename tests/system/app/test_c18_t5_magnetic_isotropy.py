"""Exercise the production magnetic dialog with real engine results and native input."""

import pytest

from tests.integration.app.native_actor import streamed_actor  # noqa: F401

CASES = [
    'isotropy_gamma_toggle_preserves_subgroups',
    'isotropy_p1_fifth_has_two_parameter_line',
    'isotropy_refusal_preserves_subgroup_choice',
]
NATIVE_FILE = 'tst_magnetic_isotropy.qml'
NATIVE_SELECTORS = {
    f'test_real_isotropy_dialog[{case}]': 'MagneticIsotropy::test_' + case for case in CASES
}


@pytest.mark.parametrize('case', CASES)
def test_real_isotropy_dialog(case, streamed_actor):  # noqa: F811
    streamed_actor.run('MagneticIsotropy::test_' + case)
