"""A saved experiment ID with a dot remains readable and Shared refuses before mutation."""

import importlib
import re
from functools import partial

import pytest

from tests.fixtures.joint_series import cases
from tests.fixtures.parametric_series import cases as sharing

NAMES = ('bank.2', 'bank')


def stage(root, *, declared):
    cases.base_project(root)
    analysis = root / 'analysis/analysis.edi'
    recipe = analysis.read_text().replace(
        '_minimizer.max_iterations 60', '_minimizer.max_iterations 1'
    )
    if not declared:
        recipe = recipe.replace('_fitting_mode.type joint\n', '')
    for index, (original, renamed) in enumerate(zip(cases.BANKS, NAMES, strict=True)):
        file = root / 'experiments' / f'{index}_{original}.edi'
        content = file.read_text().replace(f'data_{original}', f'data_{renamed}', 1)
        if index:
            content = content.replace('_peak.broad_gauss_w 0.15', '_peak.broad_gauss_w 0.24')
        file.rename(file.with_name(f'{index}_{renamed}.edi')).write_text(content)
        recipe = recipe.replace(f'{original} 1', f'{renamed} 1')
    analysis.write_text(recipe)


def state(project):
    phase = project.structures[0].cell
    return (
        phase.length_a.value,
        phase.length_b.value,
        tuple(
            (
                exp.instrument_profile.broad_gauss_w.value,
                exp.instrument_profile.broad_gauss_w.free,
                tuple((float(point.position), point.intensity.value) for point in exp.background),
            )
            for exp in project.experiments
        ),
    )


@pytest.mark.parametrize('operation', ['calculate', 'fit', 'fit_joint'])
def test_joint_shared_refusal_names_the_dotted_experiment(tmp_path, operation):
    edi = importlib.import_module('edi')
    root = tmp_path / 'project'
    stage(root, declared=operation != 'fit_joint')
    control = edi.Project.load(root)
    control.analysis.calculate()
    assert len(control.experiments['bank.2'].data.intensity_calc) > 0, (
        'A project with the dotted name and no Shared row remains calculable'
    )

    sharing.append_shared(root, ['bank.2.instrument_profile.broad_gauss_w'])
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text()
        + '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        + 'a phase.cell.length_a\nb phase.cell.length_b\n'
        + 'loop_\n_constraint.id\n_constraint.expression\nrelation "b = a + 0.75"\n'
    )
    bank = root / 'experiments/0_bank.2.edi'
    bank.write_text(
        bank.read_text()
        + '\n_background_estimate.mode auto\n'
        + '_background_estimate.method snip\n_background_estimate.n_points 7\n'
        + '_background_estimate.use_model subtract\n'
    )
    project = edi.Project.load(root)
    assert tuple(experiment.name for experiment in project.experiments) == NAMES, (
        'Opening an existing project retains both names and its Shared row'
    )
    phase = project.structures[0].cell
    phase.length_a.value = 4.7
    before = state(project)
    assert before[1] != pytest.approx(before[0] + 0.75), (
        'The pending relation would change the dependent value if applied before refusing'
    )
    receipts = []
    attempt = (
        partial(project.fit_joint, on_start=receipts.append)
        if operation == 'fit_joint'
        else getattr(project.analysis, operation)
    )
    with pytest.raises(
        (ValueError, RuntimeError), match=rf'(?is)(?=.*{re.escape("bank.2")})(?=.*rename)'
    ):
        attempt()
    # Reading intensity_calc is itself a lazy calculation, so it must also refuse.
    with pytest.raises(ValueError, match=r'(?is)(?=.*bank[.]2)(?=.*rename)'):
        _ = project.experiments['bank.2'].data.intensity_calc
    assert not receipts, 'The direct joint fit never starts'
    assert state(project) == before, (
        'A refused operation leaves the pending relation, Shared values and calculation untouched'
    )
