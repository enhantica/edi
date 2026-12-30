"""The Python project reader preserves experiment ownership and measured bank records."""

import re
from pathlib import Path

import edi
import gemmi
import pytest

ROOT = Path(__file__).resolve().parents[3]
WISH = ROOT / 'tests/fixtures/projects/pd-neut-tof_ncaf-wish-5bank_start-5/project'
LEGACY = ROOT / 'tests/fixtures/projects/pd-xray-cwl_lif/project'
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
    assert [dataset.name for dataset in datasets] == ['wish'], (
        'The WISH measurement has one dataset named wish'
    )
    banks = datasets[0].banks
    assert tuple(bank.name for bank in banks) == BANKS, (
        'The dataset owns the five original banks in their original order'
    )
    reference = source_rows()
    for bank in banks:
        assert project.experiments[bank.name].name == bank.name, (
            'Each original bank is still directly addressable by its block ID'
        )
        observed = list(zip(*(getattr(bank.data, column) for column in COLUMNS), strict=True))
        expected = reference[bank.name]
        assert len(expected) > 10 and len(observed) == len(expected), (
            f'Bank {bank.name} preserves the original number of observations'
        )
        for position in (0, len(expected) // 2, len(expected) - 1):
            assert observed[position] == pytest.approx(expected[position], rel=1e-10), (
                f'Bank {bank.name} retains time, intensity and uncertainty at {position}'
            )


def assert_experiment_blocks(project_dir, experiment_name, block_names, *, dataset_id=None):
    experiment_file = project_dir / 'experiments' / f'{experiment_name}.edi'
    assert sorted(experiment_file.parent.rglob('*.edi')) == [experiment_file], (
        f'The project stores its one experiment in {experiment_file.name}'
    )
    document = gemmi.cif.read_file(str(experiment_file))
    assert tuple(block.name for block in document) == block_names, (
        f'{experiment_file.name} holds one data_ block for each pattern in order'
    )
    for block in document:
        assert cif_values(block, '_edi.dataset_id') == ([dataset_id] if dataset_id else []), (
            f'{block.name} preserves its declared dataset membership'
        )
    for path in project_dir.rglob('*.edi'):
        assert not re.search(r'(?im)^[ \t]*_experiment\.datasets(?=\s|$)', path.read_text()), (
            f'Saving datasets adds no membership field to {path.name}'
        )
    return document


def cif_values(block, tag):
    values = []
    for raw in block.find_values(tag):
        value = raw if raw in {'.', '?'} else gemmi.cif.as_string(raw)
        try:
            values.append(float(value))
        except ValueError:
            values.append(value)
    return values


def measured(experiment):
    data = experiment.data
    return data is not None and data.intensity_meas is not None and len(data.intensity_meas) > 0


def test_python_wish_experiment_retains_all_banks_after_save(tmp_path):
    project = edi.Project.load(WISH)
    destination = tmp_path / 'python-save'
    project.save_as(destination)
    assert_experiment_blocks(WISH, 'wish', BANKS, dataset_id='wish')
    assert_experiment_blocks(destination, 'wish', BANKS, dataset_id='wish')
    assert_wish(project)
    assert_wish(edi.Project.load(destination))


def test_legacy_bundled_lif_resaves_as_one_block(tmp_path):
    original = assert_experiment_blocks(LEGACY, 'cu_ka', ('cu_ka',))
    project = edi.Project.load(LEGACY)
    assert [experiment.name for experiment in project.experiments] == ['cu_ka'], (
        'A legacy calculation-only project opens with its original experiment identity'
    )
    experiment = project.experiments[0]
    assert not measured(experiment), 'Opening a legacy simulation adds no measured observations'
    destination = tmp_path / 'legacy-save'
    project.save_as(destination)
    written = assert_experiment_blocks(destination, 'cu_ka', ('cu_ka',))
    original_block = original.sole_block()
    written_block = written.sole_block()
    for item in original_block:
        tags = [item.pair[0]] if item.pair else item.loop.tags
        for tag in tags:
            if tag != '_edi.schema_version':
                assert cif_values(written_block, tag) == cif_values(original_block, tag), (
                    f'The resaved legacy block preserves the authored {tag} values'
                )
    reopened = edi.Project.load(destination)
    assert [experiment.name for experiment in reopened.experiments] == ['cu_ka'], (
        'The legacy calculation-only experiment keeps its identity after a modern save'
    )
    assert not measured(reopened.experiments[0]), (
        'Saving and reopening the legacy simulation keeps it calculation-only'
    )
