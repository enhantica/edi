"""Jana powder layout checks from the published Cookbook jobs and seam table."""

import math
import re
from pathlib import Path

import gemmi
import numpy as np
import pytest

from tests.fixtures.project_exports import powder, surface

PROGRAM = 'Jana2020'
PROJECT_FILES = {'project.m40', 'project.m41', 'project.m50', 'project.m90'}
CW_NEUTRON = {'_instrument.setup_wavelength': 2.52}
M41_HEAD = {'proffun': '3', 'asymm': '0', 'strain': '0', 'bckgtype': '1', 'manbckg': '0'}


def jana_source(
    directory, *, overrides=None, sections='', background='1 0 10', links='salt 0.4()'
):
    experiment = powder.experiment_text(
        'neutron',
        overrides={**CW_NEUTRON, **(overrides or {})},
        sections=sections,
        background=background,
        links=links,
    )
    if not background:
        experiment = experiment.replace(
            'loop_\n_background.id\n_background.order\n_background.coef\n\n', ''
        )
    return powder.write_project(directory, experiment=experiment)


def jana_copy(source, folder):
    from edi import Project  # noqa: PLC0415

    main = Path(Project.load(source).export(PROGRAM, folder))
    assert main.parent == folder and main.name in PROJECT_FILES, (
        'Jana reports a member of its four-file project in the export folder'
    )
    assert {path.name for path in folder.glob('project.m*')} == PROJECT_FILES, (
        'A complete Jana powder project contains its m40, m41, m50 and m90'
    )
    return folder


def _records(text):
    return [line.strip() for line in text.splitlines() if line.strip()]


def test_jana_m90_neutron_head_and_data_follow_the_cookbook_layout(tmp_path):
    original = jana_source(tmp_path / 'Powder salt')
    copy = jana_copy(original, tmp_path / 'jana')
    records = _records((copy / 'project.m90').read_text())
    points = powder.observations('neutron')
    head = [
        'datblock Block1',
        f'nref {len(points)}',
        'radtype 2 dattype 2 pwdmethod 0',
        'lambda 2.52 lpfactor 3',
        'end',
        'Data Block1',
    ]
    assert [' '.join(line.split()) for line in records[: len(head)]] == head, (
        'The m90 records identify the neutron powder experiment before the point table'
    )
    rows = [[float(token) for token in line.split()] for line in records[len(head) :]]
    np.testing.assert_array_equal(
        rows, points, err_msg='Jana receives the measured angle, counts and standard uncertainty'
    )
    notes = (copy / 'export_notes.txt').read_text().casefold()
    assert 'profile' in notes and 'scale' in notes and 'unchecked' in notes, (
        'Jana export notes disclose that profile and scale lack a target calculation'
    )


def test_jana_m41_keeps_width_bases_flags_and_profile_header(tmp_path):
    source = jana_source(
        tmp_path / 'source',
        overrides={'_instrument.calib_twotheta_offset': 0.03},
        background='1 0 10\n2 1 10',
    )
    copy = jana_copy(source, tmp_path / 'jana')
    lines = (copy / 'project.m41').read_text().splitlines()
    end = next(index for index, line in enumerate(lines) if line.strip() == 'end')
    tokens = ' '.join(lines[:end]).split()
    declared = dict(zip(tokens[::2], tokens[1::2], strict=True))
    assert {key: declared[key] for key in M41_HEAD} == M41_HEAD, (
        'The m41 explicitly declares TCH and the Legendre basis'
    )
    assert declared['bckgnum'] == '2', 'The Legendre change of basis preserves exactly two terms'
    rows = []
    for line in lines:
        flags = line[60:].strip()
        if re.fullmatch(r'[01]+', flags):
            fields = [line[start : start + 9].strip() for start in range(0, 54, 9)]
            if all(re.fullmatch(r'[-+\d.eE]+', field) for field in fields if field):
                rows.append(([float(value) for value in fields if value], flags))
    expected = (
        ([3, 0, 0], '000'),
        ([10 * math.sqrt(2), 10 * math.sqrt(2 / 3)], '00'),
        ([powder.CELL] * 3 + [90.0] * 3, '000000'),
        ([1000 / (8 * math.log(2)), -200 / (8 * math.log(2)), 400 / (8 * math.log(2)), 0], '0000'),
        ([3, 0, 5, 0], '0000'),
    )
    assert len(rows) >= len(expected), (
        'The five ordered powder coefficient blocks have fixed-column keys'
    )
    for (numbers, keys), (target, flags) in zip(rows, expected, strict=False):
        assert numbers == pytest.approx(target, rel=1e-6), (
            'The powder block has the hand-worked angular, basis or width conversion'
        )
        assert keys == flags, 'Fixed source coefficients stay fixed in their own Jana slots'


def test_jana_m50_operators_and_m40_atom_cells(tmp_path):
    source = jana_source(tmp_path / 'source')
    folder = jana_copy(source, tmp_path / 'jana')
    model = _records((folder / 'project.m50').read_text())
    cell = next(line for line in model if line.startswith('cell '))
    assert list(map(float, cell.split()[1:])) == pytest.approx(
        [powder.CELL] * 3 + [90] * 3, abs=1e-5
    ), 'The m50 structure holds the complete independent NaCl cell'
    operations = gemmi.find_spacegroup_by_name('F m -3 m').operations()
    expected = {op.triplet() for op in operations}
    operations = [line.split(' ', 1)[1] for line in model if line.startswith('symmetry ')]
    operators = [gemmi.Op(op if ',' in op else ','.join(op.split())) for op in operations]
    actual = {
        op.translated(centre).wrap().triplet()
        for op in operators
        for centre in gemmi.find_spacegroup_by_name('F m -3 m').operations().cen_ops
    }
    assert actual == expected, 'The Jana symmetry rows and lattice preserve the full operator set'
    atoms = (folder / 'project.m40').read_text().splitlines()
    assert int(atoms[0].split()[0]) == len(powder.ATOMS), (
        'The fixed-column m40 states the number of NaCl sites'
    )
    assert float(atoms[1][:9]) == pytest.approx(1), 'The unchecked Jana phase scale starts at one'
    assert atoms[1][60:].strip().startswith('1'), (
        'The Jana scale flag remains free for its first fit'
    )
    for i, (label, _, x, uiso) in enumerate(powder.ATOMS):
        line, displacement = atoms[5 + 2 * i : 7 + 2 * i]
        assert line[:8].strip() == label, 'The atom label occupies the first eight columns'
        assert [float(line[start : start + 9]) for start in (27, 36, 45)] == pytest.approx(
            [x] * 3, abs=1e-5
        ), 'The atom coordinates occupy the fixed fields read by GSAS-II'
        assert float(line[18:27]) == pytest.approx(4 / 192, abs=1e-5), (
            'The Jana site occupation is chemical occupancy times site over general multiplicity'
        )
        assert float(displacement[:9]) == pytest.approx(uiso, abs=1e-5), (
            'Jana2006 displacement stays in U units'
        )


@pytest.mark.parametrize(
    ('terms', 'reason'),
    [
        ({'_instrument.setup_wavelength': '2.52()'}, r'(?i)wavelength|lambda'),
        (
            {
                '_instrument.setup_wavelength_2': 2.53,
                '_instrument.setup_wavelength_2_to_1_ratio': 0.4,
            },
            r'(?i)wavelength|doublet',
        ),
        ({'_experiment_type.radiation_probe': 'xray'}, r'(?i)neutron|x.ray'),
        ({'_instrument.setup_polarization_coefficient': 0.2}, r'(?i)polari'),
        (
            {
                '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
                '_instrument_profile.asym_fcj_sl': 0.01,
                '_instrument_profile.asym_fcj_dl': 0.01,
            },
            r'(?i)FCJ|asymmetry|aperture',
        ),
        ({'_instrument.calib_sample_displacement': 0.03}, r'(?i)displacement'),
        ({'_absorption.type': 'cylinder-hewat', '_absorption.mu_r': 0.3}, r'(?i)absorption'),
    ],
    ids=[
        'free-wavelength',
        'second-wavelength',
        'x-rays',
        'polarised',
        'fcj',
        'displacement',
        'absorption',
    ],
)
def test_jana_refusals_name_the_unsupported_instrument_item(tmp_path, terms, reason):
    source = jana_source(tmp_path / 'source', overrides=terms)
    surface.refusal(source, tmp_path / 'jana', PROGRAM, reason)


@pytest.mark.parametrize('fixed', [False, True], ids=['fixed-source', 'fixed-request'])
def test_jana_needs_a_free_scale(tmp_path, fixed):
    source = jana_source(tmp_path / 'source', links='salt 0.4()' if fixed else 'salt 0.4')
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)scale|fixed', fixed=fixed)


def test_jana_cannot_hold_excluded_powder_points(tmp_path):
    source = jana_source(
        tmp_path / 'source',
        sections=(
            'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 30 31\n'
        ),
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)excl|mask')


@pytest.mark.parametrize('interface', ['native', 'python'])
def test_jana_cli_writes_the_same_four_files(tmp_path, interface):
    source = jana_source(tmp_path / 'Powder salt')
    before = powder.snapshot(source)
    model = jana_copy(source, tmp_path / 'api')
    output = tmp_path / 'command'
    call = surface.command_export(source, output, PROGRAM, interface)
    assert call.returncode == 0, 'Both CLI surfaces route to the Jana exporter: ' + call.stderr
    for name in sorted(PROJECT_FILES):
        assert (output / name).read_bytes() == (model / name).read_bytes(), (
            'The corresponding Jana file has identical bytes from both interfaces: ' + name
        )
    assert powder.snapshot(source) == before, (
        'Jana writes its project without modifying the source files'
    )


def test_jana_refuses_time_of_flight(tmp_path):
    source = powder.write_project(tmp_path / 'source', 'tof')
    surface.refusal(
        source, tmp_path / 'jana', PROGRAM, r'(?i)time.of.flight|TOF|constant.wavelength'
    )


@pytest.mark.parametrize('method', ['le_bail', 'pawley'])
def test_jana_names_the_unsupported_extracted_intensity_mode(tmp_path, method):
    source = powder.write_project(
        tmp_path / 'source',
        structure=powder.phase_text(
            extras=f'_structure.calc_method {method}',
        ),
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, '(?i)' + method.replace('_', r'[\s_-]+'))


@pytest.mark.parametrize('variation', ['two-phases', 'two-patterns'])
def test_jana_needs_one_phase_and_one_pattern(tmp_path, variation):
    source = jana_source(
        tmp_path / 'source',
        links='salt 0.4()\nsecond 0.1' if variation == 'two-phases' else 'salt 0.4()',
    )
    if variation == 'two-phases':
        (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    else:
        text = powder.experiment_text('neutron', name='second', overrides=CW_NEUTRON)
        (source / 'experiments/second.edi').write_text(text)
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)phase|pattern|one')


@pytest.mark.parametrize('values', ['1 10 15()\n2 110 30()', '1 10 15\n2 110 30()'])
def test_jana_refuses_free_line_background(tmp_path, values):
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + values + '\n'
    )
    source = jana_source(
        tmp_path / 'source',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)background|segment|fixed')


def test_jana_refuses_a_polynomial_outside_the_background_bound(tmp_path):
    values = '\n'.join(f'{i} {10 + i} {200 * (i % 2)}' for i in range(101))
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n' + values + '\n'
    )
    source = jana_source(
        tmp_path / 'source',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    )
    surface.refusal(source, tmp_path / 'jana', PROGRAM, r'(?i)background|segment|polynomial')
