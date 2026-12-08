"""currentness under 's lazy non-UI read rule."""

import os
from pathlib import Path

import edi
import numpy as np
import pytest
import test_c13_t4_march as march

from tests.fixtures.project_save.computed_columns import check as check_computed

MEASUREMENT_REFUSAL = r'(?i)measured|observations|new experiment|already.*data'

ROOT = Path(__file__).resolve().parents[3]
CORPUS = Path(os.environ.get('EDI_CRYSTA_CORPUS_ROOT', ROOT / 'build/crysta-src/tests/fitting'))


def write_input(project, route):
    if route == 'parameter':
        project.experiment.linked_structure.scale.value *= 1.25
    elif route == 'cell':
        project.structure.cell.length_a.value *= 1.01
    elif route == 'site':
        project.structure.atom_sites[0].occupancy.value *= 0.875
    elif route in {'measured', 'measured-su'}:
        name = 'intensity_meas' if route == 'measured' else 'intensity_meas_su'
        data = project.experiment.data
        values = list(getattr(data, name))
        values[0] += 0.25
        with pytest.raises((ValueError, RuntimeError), match=MEASUREMENT_REFUSAL):
            setattr(data, name, values)
    elif route == 'structure-replacement':
        project.structure = edi.Project.load(CORPUS / 'si-sepd-s2/project').structure
    elif route == 'data-replacement':
        data = project.experiment.data
        replacement = edi.PdTofData(
            time_of_flight=list(data.axis()),
            intensity_meas=list(data.intensity_meas),
            intensity_meas_su=list(data.intensity_meas_su),
        )
        with pytest.raises((ValueError, RuntimeError), match=MEASUREMENT_REFUSAL):
            project.experiment.data = replacement
    elif route == 'exclusions':
        project.experiment.excluded_regions = [(2000, 2100)]
    elif route == 'refused-cell':
        # A negative length is refused by the setter; zero reaches the lazy
        # metric calculation and must still refuse before returning old data.
        project.structure.cell.length_a.value = 0
    else:
        raise AssertionError(f' unknown test edit route: {route}')


def column(project, category):
    return (
        project.experiment.data.intensity_calc
        if category == 'data'
        else project.experiment.refln.index_h
    )


def saved_text(project, tmp_path):
    tmp_path.mkdir(parents=True, exist_ok=True)
    destination = tmp_path / 'saved'
    project.save_as(destination)
    return next((destination / 'experiments').glob('*.edi')).read_text()


def tag(category):
    return '_data.intensity_calc' if category == 'data' else '_refln.index_h'


@pytest.mark.parametrize('category', ['data', 'refln'])
@pytest.mark.parametrize('route', ['cell', 'refused-cell'])
def test_retained_category_rechecks_its_live_owner(tmp_path, route, category):
    project = edi.Project.load(CORPUS / 'si-sepd-s2/project')
    project.analysis.calculate()
    retained = project.experiment.data if category == 'data' else project.experiment.refln
    assert np.asarray(column(project, category)).size, (
        ' retained-category control starts from a published value'
    )
    write_input(project, route)
    if route == 'refused-cell':
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)cell|calculat|invalid'):
            _ = retained.intensity_calc if category == 'data' else retained.index_h
        return
    observed = retained.intensity_calc if category == 'data' else retained.index_h
    assert np.asarray(observed).size, (
        ' a held edi category must lazily recalculate after a live-owner edit'
    )
    assert tag(category) in saved_text(project, tmp_path), (
        ' a held category read publishes current output savable under its live owner'
    )


def three_point_input(source):
    march._project(source, None)
    experiment = source / 'experiments/experiment.edi'
    text = experiment.read_text() + (
        '\n_background.type line-segment\nloop_\n_background.id\n'
        '_background.position\n_background.intensity\n'
        'left 0 0\nright 180 0\n'
    )
    experiment.write_text(text)
    return text


def test_mixed_bank_save_precedes_lazy_recalculation(tmp_path):
    # The three-point inputs preserve the Bragg witness and give the independent
    # background interpolation check explicit anchors on both banks.
    source = tmp_path / 'two-bank-input'
    original = three_point_input(source)
    assert original.startswith('data_experiment\n'), (
        'the two-bank control must duplicate the declared three-point bank exactly'
    )
    (source / 'experiments/experiment_copy.edi').write_text(
        original.replace('data_experiment\n', 'data_experiment_copy\n', 1)
    )
    project = edi.Project.load(source)
    assert len(project.experiments) == 2, (
        ' mixed-bank control requires independently editable banks'
    )
    project.analysis.calculate()
    current_bank, edited_bank = project.experiments
    assert (
        np.asarray(current_bank.data.intensity_calc).size
        and np.asarray(edited_bank.data.intensity_calc).size
    ), ' both banks must start calculated'
    edited_bank.linked_structure.scale.value *= 1.25
    destination = tmp_path / 'mixed-bank'
    project.save_as(destination)
    current_file = (destination / 'experiments' / f'{current_bank.name}.edi').read_text()
    edited_file = (destination / 'experiments' / f'{edited_bank.name}.edi').read_text()
    assert '_data.intensity_calc' in current_file and '_refln.index_h' in current_file, (
        ' a bank-local edit leaves the untouched bank savable as current'
    )
    assert '_data.intensity_calc' in edited_file and '_refln.index_h' in edited_file, (
        'Save renews a held stale bank from its own saved inputs before a non-UI read'
    )
    check_computed(destination, edi)
    assert np.asarray(edited_bank.data.intensity_calc).size, (
        ' the first edited-bank read recalculates its current model'
    )
    recalculated = tmp_path / 'recalculated'
    project.save_as(recalculated)
    assert (
        '_data.intensity_calc'
        in (recalculated / 'experiments' / f'{edited_bank.name}.edi').read_text()
    ), ' the edited bank becomes savable after its lazy calculation'


@pytest.mark.parametrize('route', ['parameter', 'measured', 'measured-su'])
def test_equal_write_stales_before_read_then_recalculates(tmp_path, route):
    if route == 'parameter':
        project = edi.Project.load(CORPUS / 'si-sepd-s2/project')
    else:
        # Keep the save-and-reopen check within the integration budget. The
        # non-equal measured-write cases below still use the full TOF corpus.
        source = tmp_path / 'measured-input'
        three_point_input(source)
        project = edi.Project.load(source)
    project.analysis.calculate()
    if route == 'parameter':
        parameter = project.experiment.linked_structure.scale
        parameter.value = parameter.value
    else:
        name = 'intensity_meas' if route == 'measured' else 'intensity_meas_su'
        data = project.experiment.data
        before = np.asarray(data.intensity_calc).copy()
        with pytest.raises((ValueError, RuntimeError), match=MEASUREMENT_REFUSAL):
            setattr(data, name, list(getattr(data, name)))
    assert '_data.intensity_calc' in saved_text(project, tmp_path / route), (
        'Save retains current results after an equal dependency edit or measured-write refusal'
    )
    check_computed(tmp_path / route / 'saved', edi)
    if route != 'parameter':
        np.testing.assert_array_equal(
            data.intensity_calc,
            before,
            err_msg='An equal measured write preserves the current result',
        )
    assert np.asarray(project.experiment.data.intensity_calc).size, (
        'An equal-write attempt leaves a usable non-UI calculated column'
    )


@pytest.mark.parametrize('category', ['data', 'refln'])
@pytest.mark.parametrize(
    'route',
    [
        'parameter',
        'cell',
        'site',
        'measured',
        'measured-su',
        'structure-replacement',
        'data-replacement',
        'exclusions',
        'refused-cell',
    ],
)
def test_edited_category_reads_current_or_raises(tmp_path, route, category):
    project = edi.Project.load(CORPUS / 'si-sepd-s2/project')
    project.analysis.calculate()
    assert np.asarray(column(project, category)).size, (
        ' freshness witness begins with a published computed unit'
    )
    before = np.asarray(column(project, category)).copy()
    write_input(project, route)
    if route == 'refused-cell':
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)cell|calculat|invalid'):
            _ = column(project, category)
        return
    observed = np.asarray(column(project, category))
    if route in {'measured', 'measured-su', 'data-replacement'}:
        np.testing.assert_array_equal(
            observed,
            before,
            err_msg='A refused observation write leaves its computed column current',
        )
    assert observed.size, (
        ' an edited non-UI read computes current rows on this partly included grid'
    )
    assert tag(category) in saved_text(project, tmp_path / route / category), (
        ' a successful non-UI read publishes current output after every edit route'
    )
