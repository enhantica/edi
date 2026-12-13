"""An independently authored ISO payload retains its declarations through a real fit."""

import edi as api

from tests.fixtures.magnetic_pnma import commensurate as cases
from tests.fixtures.magnetic_pnma import reference as ref


def iso_fit_bank():
    from conftest import corpus_case_dir  # noqa: PLC0415 - load the linked corpus witness

    measured = corpus_case_dir('cosio-d20-s1') / 'project/experiments/d20.edi'
    columns = ref.columns(measured.read_text())
    measured_rows = zip(
        *(columns['_data.' + tag] for tag in ('two_theta', 'intensity_meas', 'intensity_meas_su')),
        strict=True,
    )
    window = [' '.join(row) for row in measured_rows if 22 <= float(row[0]) <= 25]
    assert len(window) == 30, 'The pinned D20 window includes thirty measured points'
    bank = (ref.ROOT / 'experiment.edi').read_text()
    header = bank.split('_data.intensity_meas_su\n', 1)[0] + '_data.intensity_meas_su\n'
    return header.replace('cosio 1.817226', 'cosio 1.817226()') + '\n'.join(window) + '\n'


ISO_COUNTS = (
    '_iso_displacivemode_number',
    '_iso_occupancymode_number',
    '_iso_strainmode_number',
    '_iso_rotationalmode_number',
)


def archived_iso_counts(source):
    original = ref.columns(source)
    expected = {key: original[key] for key in ISO_COUNTS}
    assert all(value == ['0'] for value in expected.values()), (
        'The independent CoSiO capture explicitly writes zero for every absent distortion family'
    )
    return expected


def saved_iso_counts(stage):
    columns = ref.columns((stage / 'structures/cosio.edi').read_text())
    return {key: columns.get(key) for key in ISO_COUNTS}


def test_published_iso_counts_survive_save_and_reopen(tmp_path):
    source = (ref.ROOT / 'cosio/isodistort.mcif').read_text()
    expected = archived_iso_counts(source)
    text = source.replace('data_isodistort-output', 'data_cosio', 1)
    model = api.Project.load(ref.project(tmp_path / 'input', text, iso_fit_bank()))
    model.save_as(tmp_path / 'save')
    restored = api.Project.load(tmp_path / 'save')
    restored.save_as(tmp_path / 'reopen')
    assert (
        saved_iso_counts(tmp_path / 'save') == saved_iso_counts(tmp_path / 'reopen') == expected
    ), 'Native Save and reopen preserve every zero declaration from the complete ISO capture'


def test_non_regenerated_iso_counts_survive_a_fit_and_edit(tmp_path):
    source = (ref.ROOT / 'cosio/isodistort.mcif').read_text()
    expected = archived_iso_counts(source)
    compact = cases.magnetic_cif(cases.structure(**cases.VALID['anti-translation-in-centring']))
    text = compact + '\n' + '\n'.join(f'{key} {values[0]}' for key, values in expected.items())
    staged = ref.project(tmp_path / 'input', text, iso_fit_bank())
    model = api.Project.load(staged)
    snapshots = {}
    for step in ('save', 'reopen', 'fit', 'edit'):
        if step == 'fit':
            result = model.analysis.fit()
            assert result.iterations > 0, 'The scaled measured profile completes a real fit'
        if step == 'edit':
            cell = model.structure.cell
            cell.length_a.value += 0.001
        output = tmp_path / step
        model.save_as(output)
        snapshots[step] = saved_iso_counts(output)
        if step in {'save', 'fit', 'edit'}:
            model = api.Project.load(output)
    assert snapshots == dict.fromkeys(snapshots, expected), (
        'Every retained zero declaration survives each save, reopen, fit and edit'
    )
