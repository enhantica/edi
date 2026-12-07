"""The Python project reader preserves experiment ownership and measured bank records."""

import re
from pathlib import Path

import edi
import gemmi
import pytest

ROOT = Path(__file__).resolve().parents[3]
WISH = ROOT / 'docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project'
LEGACY = ROOT / 'app/examples/pd-xray-cwl_lif/project'
BANKS = ('wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6')
COLUMNS = ('time_of_flight', 'intensity_meas', 'intensity_meas_su')


def source_rows():
    """Read the fixed observations of the five-bank pre-grouping project."""
    reference = ROOT / 'tests/fixtures/fit_tables/five/experiments'
    return {
        bank: [
            tuple(float(value) for value in row)
            for row in gemmi.cif
            .read_file(str(reference / f'{bank}.edi'))
            .sole_block()
            .find([f'_data.{name}' for name in COLUMNS])
        ]
        for bank in BANKS
    }


def assert_wish(project):
    experiments = list(project.experiments)
    assert [experiment.name for experiment in experiments] == ['wish'], (
        'Five WISH banks belong to one named experiment and keep one measurement setup'
    )
    datasets = list(experiments[0].datasets)
    assert tuple(dataset.name for dataset in datasets) == BANKS, (
        'The experiment owns the five original banks in their original order'
    )
    reference = source_rows()
    for dataset in datasets:
        observed = list(zip(*(getattr(dataset.data, column) for column in COLUMNS), strict=True))
        expected = reference[dataset.name]
        assert len(expected) > 10 and len(observed) == len(expected), (
            f'Bank {dataset.name} preserves the original number of observations'
        )
        for position in (0, len(expected) // 2, len(expected) - 1):
            assert observed[position] == pytest.approx(expected[position], rel=1e-10), (
                f'Bank {dataset.name} retains time, intensity and uncertainty at {position}'
            )


def assert_dataset_field(project_dir):
    records = [project_dir / 'project.edi', *(project_dir / 'experiments').glob('*.edi')]
    assert any(
        re.search(r'(?m)^_experiment\.datasets(?:[ \t]|$)', path.read_text()) for path in records
    ), 'The saved project declares its ownership in the _experiment.datasets field'


def measured(experiment):
    data = experiment.data
    return data is not None and data.intensity_meas is not None and len(data.intensity_meas) > 0


def test_python_wish_experiment_retains_all_banks_after_save(tmp_path):
    project = edi.Project.load(WISH)
    assert_wish(project)
    destination = tmp_path / 'python-save'
    project.save_as(destination)
    assert_dataset_field(destination)
    assert_wish(edi.Project.load(destination))


def test_legacy_bundled_lif_opens_without_a_dataset_field(tmp_path):
    assert not any(
        re.search(r'(?m)^_experiment\.datasets(?:[ \t]|$)', path.read_text())
        for path in LEGACY.rglob('*.edi')
    ), 'The retained LiF example exercises the previous format'
    project = edi.Project.load(LEGACY)
    assert [experiment.name for experiment in project.experiments] == ['cu_ka'], (
        'A legacy calculation-only project opens with its original experiment identity'
    )
    experiment = project.experiments[0]
    assert not measured(experiment), 'Opening a legacy simulation adds no measured observations'
    destination = tmp_path / 'legacy-save'
    project.save_as(destination)
    reopened = edi.Project.load(destination)
    assert [experiment.name for experiment in reopened.experiments] == ['cu_ka'], (
        'The legacy calculation-only experiment keeps its identity after a modern save'
    )
    assert not measured(reopened.experiments[0]), (
        'Saving and reopening the legacy simulation keeps it calculation-only'
    )
