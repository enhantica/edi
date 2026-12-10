"""A saved experiment ID with a dot remains readable."""

import re

import edi
import pytest

from tests.fixtures.joint_series import cases as joint
from tests.fixtures.parametric_series import cases as sharing


@pytest.mark.parametrize('operation', ['calculate', 'fit'])
def test_joint_shared_refusal_names_the_dotted_experiment(tmp_path, operation):
    root = joint.base_project(tmp_path / 'project')
    for index, (old, name) in enumerate(zip(joint.BANKS, ('bank.2', 'bank'), strict=True)):
        file = root / 'experiments' / f'{index}_{old}.edi'
        content = file.read_text().replace(f'data_{old}\n', f'data_{name}\n', 1)
        file.write_text(content)
    analysis = root / 'analysis/analysis.edi'
    original = (
        analysis.read_text().replace('zeta 1\n', 'bank.2 1\n').replace('alpha 1\n', 'bank 1\n')
    )
    analysis.write_text(original)
    control = edi.Project.load(root)
    control.analysis.calculate()
    assert len(control.experiments['bank.2'].data.intensity_calc) > 0, (
        'An ordinary project with the dotted name must still be calculable'
    )

    sharing.append_shared(root, ['bank.2.peak.broad_gauss_w'])
    project = edi.Project.load(root)
    assert [experiment.name for experiment in project.experiments] == ['bank.2', 'bank'], (
        'Opening a project with an existing Shared row preserves its two experiment names'
    )
    with pytest.raises(
        (ValueError, RuntimeError),
        match=rf'(?is)(?=.*{re.escape("bank.2")})(?=.*rename)',
    ):
        getattr(project.analysis, operation)()
