"""A saved experiment ID with a dot remains readable."""

import re
import shutil

import edi
import pytest

from tests.conftest import corpus_case_dir
from tests.fixtures.parametric_series import cases as sharing


@pytest.mark.parametrize('operation', ['calculate', 'fit'])
def test_joint_shared_refusal_names_the_dotted_experiment(tmp_path, operation):
    root = tmp_path / 'project'
    shutil.copytree(corpus_case_dir('ncaf-wish-2bank-s3') / 'project', root)
    analysis = root / 'analysis/analysis.edi'
    recipe = analysis.read_text().replace(
        '_minimizer.max_iterations 1000', '_minimizer.max_iterations 1'
    )
    names = ('bank.2', 'bank')
    for index, (original, renamed) in enumerate(zip(('wish_4_7', 'wish_5_6'), names, strict=True)):
        file = root / 'experiments' / f'{original}.edi'
        content = file.read_text().replace(f'data_{original}', f'data_{renamed}', 1)
        file.rename(file.with_name(f'{index}_{renamed}.edi')).write_text(content)
        recipe = recipe.replace(f'{original} 1.0', f'{renamed} 1.0')
    analysis.write_text(recipe)
    control = edi.Project.load(root)
    control.analysis.calculate()
    assert len(control.experiments['bank.2'].data.intensity_calc) > 0, (
        'An ordinary project with the dotted name must still be calculable'
    )

    sharing.append_shared(root, ['bank.2.peak.broad_gauss_sigma_2'])
    project = edi.Project.load(root)
    assert tuple(experiment.name for experiment in project.experiments) == names, (
        'Opening a project with an existing Shared row preserves its two experiment names'
    )
    with pytest.raises(
        (ValueError, RuntimeError),
        match=rf'(?is)(?=.*{re.escape("bank.2")})(?=.*rename)',
    ):
        getattr(project.analysis, operation)()
