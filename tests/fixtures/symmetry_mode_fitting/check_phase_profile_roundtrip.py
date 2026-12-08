"""FullProf's D1B phases keep their own widths through calculate, refine and Save."""

import re
import shutil
from pathlib import Path

import edi
import gemmi
import numpy as np

D1B = Path(__file__).with_name('d1b')
PHASE_HEADER = re.compile(r'^!\s+Data for PHASE number:.*$', re.MULTILINE)
WIDTH_ROW = re.compile(r'(^!\s+U\s+V\s+W[^\n]*\n)[^\n]+', re.MULTILINE)
WIDTH_KEYS = ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w')


def widths(phase: str) -> tuple[float, ...]:
    row = WIDTH_ROW.search(phase)
    assert row is not None
    return tuple(map(float, row[0].splitlines()[1].split()[:3]))


def renumber(phase: str, ordinal: int) -> str:
    return re.sub(r'(PHASE number:\s*|Phase #\s*)[12]', rf'\g<1>{ordinal}', phase)


def prepared_inputs(tmp_path: Path) -> tuple[Path, Path, tuple[float, ...], tuple[float, ...]]:
    shutil.copytree(D1B / 'Data-D1B', tmp_path / 'Data-D1B')
    source = D1B / 'Sequential-Modes' / 'HoBaCuO-LT_y0modes.pcr'
    raw = source.read_text()
    first, second = (match.start() for match in PHASE_HEADER.finditer(raw))
    end = raw.index('!  2Th1/TOF1', second)
    initial, nuclear, vanadium, tail = raw[:first], raw[first:second], raw[second:end], raw[end:]
    reordered = tmp_path / 'reordered'
    reordered.mkdir()
    reordered_pcr = reordered / source.name
    reordered_pcr.write_text(initial + renumber(vanadium, 1) + renumber(nuclear, 2) + tail)
    shutil.copyfile(source.with_name('hkl2_1.hkl'), reordered / 'hkl1_1.hkl')

    common = tmp_path / 'common'
    common.mkdir()
    common_pcr = common / source.name
    nuclear_row = WIDTH_ROW.search(nuclear)
    assert nuclear_row is not None
    common_pcr.write_text(
        initial + nuclear + WIDTH_ROW.sub(lambda _: nuclear_row[0], vanadium, count=1) + tail
    )
    shutil.copyfile(source.with_name('hkl2_1.hkl'), common / 'hkl2_1.hkl')
    return reordered_pcr, common_pcr, widths(nuclear), widths(vanadium)


def calculated(project: edi.Project) -> np.ndarray:
    project.calculate()
    return np.array(project.experiments[0].data.intensity_calc)


def saved_profiles(directory: Path, reopened: edi.Project) -> dict[str, tuple[float, ...]]:
    (experiment_path,) = (directory / 'experiments').glob('*.edi')
    block = gemmi.cif.read_file(str(experiment_path)).sole_block()
    rows = block.find('_linked_structure.', ['structure_id', 'fixed_peak_profile'])
    instrument = reopened.experiments[0].instrument_profile
    defaults = {field: getattr(instrument, field).value for field in WIDTH_KEYS}
    profiles = {}
    for raw_id, raw_profile in rows:
        key = gemmi.cif.as_string(raw_id).casefold()
        profile = gemmi.cif.as_string(raw_profile)
        fields = defaults | {
            name: float(value)
            for name, value in (field.split('=', 1) for field in profile.split())
        }
        profiles[key] = tuple(fields[field] for field in WIDTH_KEYS)
    return profiles


def test_d1b_lt_preserves_both_phase_widths(tmp_path: Path) -> None:
    source = D1B / 'Sequential-Modes' / 'HoBaCuO-LT_y0modes.pcr'
    reorder, common, nuclear_widths, vanadium_widths = prepared_inputs(tmp_path)
    assert nuclear_widths != vanadium_widths
    direct = edi.Project.load(source)
    reversed_order = edi.Project.load(reorder)
    expected_widths = {
        direct.structures[0].name.casefold(): nuclear_widths,
        direct.structures[1].name.casefold(): vanadium_widths,
    }
    reference = calculated(direct)
    np.testing.assert_allclose(calculated(reversed_order), reference, rtol=1e-12, atol=1e-9)
    assert np.nanmax(np.abs(calculated(edi.Project.load(common)) - reference)) > 1e-3

    for name, project in [('original', direct), ('reversed', reversed_order)]:
        path = tmp_path / name
        project.save_as(path)
        reopened = edi.Project.load(path)
        assert saved_profiles(path, reopened) == expected_widths
        np.testing.assert_allclose(
            calculated(reopened), calculated(project), rtol=1e-12, atol=1e-7
        )
        reopened.save()
        assert saved_profiles(path, edi.Project.load(path)) == expected_widths


def test_d1b_held_phase_scale_still_refines(tmp_path: Path) -> None:
    for label in ('LT', 'HT'):
        source = D1B / 'Sequential-Modes' / f'HoBaCuO-{label}_y0modes.pcr'
        project = edi.Project.load(source)
        link = project.experiments[0].linked_structures[1]
        assert link.scale.free
        start = link.scale.value
        project._minimizer_max_iterations = 1
        project.fit()
        assert link.scale.value != start
        project.save_as(tmp_path / label)
        assert edi.Project.load(tmp_path / label).experiments[0].linked_structures[1].scale.free
