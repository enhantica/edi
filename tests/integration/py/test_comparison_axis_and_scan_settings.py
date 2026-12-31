# SPDX-License-Identifier: BSD-3-Clause
"""The x axis title of a comparison chart, and the error of wrong scan settings in a project."""

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest
from edi import verification

go = pytest.importorskip('plotly.graph_objects')
# The first figure loads plotly's templates and validators; done here, no test pays for it.
go.Figure(go.Scatter(line={'dash': 'dash'}), layout={'template': 'plotly_white'})

_ROOT = Path(__file__).resolve().parents[3]
_CLI = _ROOT / 'tests/fixtures/projects'


@pytest.mark.parametrize(
    ('case', 'title'),
    [('pd-neut-cwl_lbco-hrpt', '2θ (deg)'), ('pd-neut-tof_ceo2-pearl', 'TOF (μs)')],
    ids=['constant_wavelength', 'time_of_flight'],
)
def test_the_chart_names_the_axis_of_the_beam_mode(monkeypatch, case, title):
    shown = []
    monkeypatch.setattr(verification, 'plotting_disabled', lambda: False)
    monkeypatch.setattr(go.Figure, 'show', lambda figure, **_: shown.append(figure))
    experiment = edi.Project.load(str(_CLI / case / 'project')).experiments[0]
    pattern = np.asarray(experiment.data.intensity_meas)
    verification.plot_pattern_comparison(
        experiment,
        reference=pattern,
        candidate=pattern,
        reference_label='a',
        candidate_label='b',
        show_metrics=False,
    )
    assert shown[0].layout.xaxis2.title.text == title, (
        'the x axis of the chart names the measured quantity and its unit'
    )


_BOTH = """_sequential_fit.data_dir data
_sequential_fit.file_pattern '*.dat'

loop_
_sequential_fit_experiment.experiment_id
_sequential_fit_experiment.file_pattern
hrpt '*.dat'
"""


@pytest.mark.parametrize(
    ('settings', 'message'),
    [
        ('_sequential_fit.parallel_fits 0\n', 'need a whole number from 1 to 1024'),
        ("_sequential_fit.data_dir ''\n", '_sequential_fit.data_dir is empty'),
        (_BOTH, 'are both declared'),
    ],
    ids=['parallel_fits', 'data_dir', 'two_file_patterns'],
)
def test_wrong_scan_settings_raise_io_error(tmp_path, settings, message):
    project = tmp_path / 'project'
    shutil.copytree(_CLI / 'pd-neut-cwl_lbco-hrpt/project', project)
    analysis = project / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text(encoding='utf-8') + '\n' + settings, encoding='utf-8')
    with pytest.raises(edi.IoError, match=message) as refused:
        edi.Project.load(str(project))
    assert 'analysis.edi' in str(refused.value), 'the error names the file that holds the setting'
