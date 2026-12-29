# SPDX-License-Identifier: BSD-3-Clause
"""The start dataset of a DanMAX series, whose points are named after its file."""

import hashlib
import shutil
from pathlib import Path

import edi
import pytest

FIXTURES = Path(__file__).parent / 'fixtures'


def test_a_start_dataset_is_one_of_the_scans_own_points(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(FIXTURES / 'parametric_series' / 'cubic', project)
    shutil.rmtree(project / 'scan')
    series = project / 'scans' / 'run.h5'
    series.parent.mkdir()
    shutil.copyfile(FIXTURES / 'online_links' / 'danmax-dataxrd1d.h5', series)
    digest = hashlib.sha256(series.read_bytes()).hexdigest()
    experiment = project / 'experiments' / '0_zeta.edi'
    model = experiment.read_text().split('loop_\n_data.two_theta')[0]
    experiment.write_text(
        f'{model}_data_source.path scans/run.h5\n_data_source.member /entry/dataxrd1d/xrd\n'
        f'_data_source.digest {digest}\n'
    )
    (project / 'analysis' / 'analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type sequential\n'
        '_sequential_fit.data_dir scans\n_sequential_fit.file_pattern run.h5\n'
        '_sequential_fit.template_file run_1\n'
    )
    analysis = edi.Project.load(project).analysis
    with pytest.raises(ValueError, match='other_1'):
        analysis.template_file = 'other_1'
    assert analysis.template_file == 'run_1'
    analysis.template_file = 'run_0'
    assert analysis.template_file == 'run_0'
