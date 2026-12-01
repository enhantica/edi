"""Check raw residual arithmetic at the production joint report boundary."""

import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import ROOT


def test_pooled_report_retains_the_absolute_scale_of_joint_weights(tmp_path):
    source = ROOT / 'tests/fixtures/fit_quality/uncertainty'
    destination = tmp_path / 'project'
    shutil.copytree(source, destination)
    bank = destination / 'experiments/bank.edi'
    second = bank.read_text(encoding='utf-8').replace('data_bank', 'data_second', 1)
    bank.with_name('second.edi').write_text(second.replace('1 0 4()', '1 0 5()'), encoding='utf-8')
    analysis = destination / 'analysis/analysis.edi'
    content = analysis.read_text(encoding='utf-8').replace(
        '_fitting_mode.type single', '_fitting_mode.type joint'
    )
    analysis.write_text(
        content + '\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 0.25\nsecond 0.75\n',
        encoding='utf-8',
    )
    model = edi.Project.load(destination)
    report = model.fit_sequence(givens={'subset': ['experiments[bank].background[1].coef']})
    assert report['status'] == 'completed' and report['n_free'] == 1, (
        'The two-bank witness must publish one accepted background direction'
    )
    model.analysis.calculate()
    raw = {}
    for experiment in model.experiments:
        data = experiment.data
        raw[experiment.name] = sum(
            ((observed - calculated) / sigma) ** 2
            for observed, calculated, sigma in zip(
                data.intensity_meas, data.intensity_calc, data.intensity_meas_su, strict=True
            )
        )
    banks = {row['name']: row['chi_square'] for row in report['banks']}
    assert banks == pytest.approx(raw), 'Per-bank residuals must retain their unweighted meaning'
    assert report['n_points'] == 18, 'The fixture contains two disjoint nine-point banks'
    expected = (0.25 * raw['bank'] + 0.75 * raw['second']) / 17
    alternatives = ((raw['bank'] + raw['second']) / 17, 2 * expected)
    assert all(abs(expected - other) > 0.01 for other in alternatives), (
        'The witness must distinguish both equal weighting and normalization'
    )
    assert report['reduced_chi_square'] == pytest.approx(expected, rel=1e-10, abs=1e-12), (
        'The production pooled report must use the exact weights and N minus P'
    )
