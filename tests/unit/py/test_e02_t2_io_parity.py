"""Hidden acceptance gates for 's surviving core-owned EDI I/O."""

from __future__ import annotations

import hashlib
import json
import re
import shutil
from collections.abc import Callable
from pathlib import Path
from typing import Any

import edi
import gemmi
import pytest

from tests.fixtures.loop_parameter_ids.reference_paths import TOF_PHASE_FIELDS
from tests.fixtures.ncaf_free_flags import canonicalize
from tests.fixtures.tof_phase_widths import (
    FIXED_ZERO,
    GAUSSIAN_TOKENS,
    WIDTH_FIELDS,
    WIDTH_TRIPLETS,
    linked_width_rows,
    replace_legacy_widths,
    width_triplets,
)

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/e02_t2_ncaf_5bank'
PROJECT = FIXTURE / 'project'
CIF = FIXTURE / 'ncaf.cif'
PUBLISHED_CIF = FIXTURE / 'published_cod_1000236.cif'
CELL_NAMES = (
    'length_a',
    'length_b',
    'length_c',
    'angle_alpha',
    'angle_beta',
    'angle_gamma',
)
SITE_PARAMETER_NAMES = ('fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso')
PEAK_PARAMETER_NAMES = (
    'rise_alpha_0',
    'rise_alpha_1',
    'decay_beta_0',
    'decay_beta_1',
    'broad_gauss_sigma_0',
    'broad_gauss_sigma_1',
    'broad_gauss_sigma_2',
    'size_gauss',
    'strain_gauss',
    'broad_lorentz_gamma_0',
    'broad_lorentz_gamma_1',
    'broad_lorentz_gamma_2',
    'size_lorentz',
    'strain_lorentz',
)
INSTRUMENT_PARAMETER_NAMES = (
    'calib_d_to_tof_offset',
    'calib_d_to_tof_linear',
    'calib_d_to_tof_quadratic',
)
PUBLISHED_CELL = {
    'length_a': (10.257, 0.001),
    'length_b': (10.257, 0.001),
    'length_c': (10.257, 0.001),
    'angle_alpha': (90.0, 0.0),
    'angle_beta': (90.0, 0.0),
    'angle_gamma': (90.0, 0.0),
}
PUBLISHED_SITES = {
    'Ca1': ('Ca2+', 'b', (0.4667, 0.0, 0.25), 1.0, (0.0078, 0.0091, 0.0078)),
    'Al1': ('Al3+', 'a', (0.2482, 0.2482, 0.2482), 1.0, (0.0075, 0.0075, 0.0075)),
    'Na1': ('Na1+', 'a', (0.0847, 0.0847, 0.0847), 1.0, (0.0273, 0.0273, 0.0273)),
    'F1': ('F1-', 'c', (0.1387, 0.3062, 0.1206), 1.0, (0.0114, 0.0127, 0.0125)),
    'F2': ('F1-', 'c', (0.3640, 0.3627, 0.1873), 1.0, (0.0131, 0.0147, 0.0154)),
    'F3': ('F1-', 'a', (0.4614, 0.4614, 0.4614), 1.0, (0.0104, 0.0104, 0.0104)),
}


def _load_json(name: str) -> dict[str, Any]:
    return json.loads((FIXTURE / name).read_text())


def _parameter_triplet(parameter: object) -> list[object]:
    number = parameter.uncertainty
    assert parameter.uncertainty_state == ('none' if number is None else 'known', number), (
        'No parameter of the reference project has an unknown uncertainty'
    )
    return [float(parameter.value), number, bool(parameter.free)]


def _as_sequence(value: object) -> list[object]:
    if isinstance(value, dict):
        return list(value.values())
    values = getattr(value, 'values', None)
    if callable(values):
        return list(values())
    return list(value)  # type: ignore[arg-type]


def _peak_type_token(value: object) -> str:
    return {
        'PeakProfileTypeEnum.TOF_JORGENSEN': 'tof_jorgensen',
        'PeakProfileTypeEnum.TOF_JORGENSEN_VON_DREELE': 'tof_jorgensen_von_dreele',
        'PeakProfileTypeEnum.CWL_TCH_PSEUDO_VOIGT': 'cwl_tch_pseudo_voigt',
    }[str(value)]


def _project_snapshot(project: object) -> dict[str, object]:
    parameters: list[list[object]] = []
    metadata: dict[str, object] = {}
    structure = project.structure

    parameters.extend(
        [
            f'structure.cell.{name}',
            *_parameter_triplet(getattr(structure.cell, name)),
        ]
        for name in CELL_NAMES
    )
    metadata['structure.space_group.name_h_m'] = str(structure.space_group.name_h_m)

    for site in _as_sequence(structure.atom_sites):
        label = str(site.id)
        prefix = f'structure.atom_sites[{label}].'
        metadata[prefix + 'type_symbol'] = str(site.type_symbol)
        metadata[prefix + 'wyckoff_letter'] = str(site.wyckoff_letter)
        parameters.extend(
            [prefix + name, *_parameter_triplet(getattr(site, name))]
            for name in SITE_PARAMETER_NAMES
        )

    metadata['analysis.fitting_mode'] = str(project.analysis.fitting_mode)
    for experiment in _as_sequence(project.experiments):
        name = str(experiment.name)
        prefix = f'experiments[{name}].'
        metadata[prefix + 'peak_profile.function'] = _peak_type_token(
            experiment.peak_profile.function
        )
        metadata[prefix + 'instrument.setup_twotheta_bank'] = float(
            experiment.instrument.setup_twotheta_bank.value
        )
        metadata[prefix + 'peak_profile.cutoff_widths'] = float(
            experiment.peak_profile.cutoff_widths
        )
        metadata[prefix + 'dataset_weight'] = float(experiment.dataset_weight)
        metadata[prefix + 'excluded_regions'] = [
            [float(start), float(end)] for start, end in experiment.excluded_regions
        ]
        phase_rows = linked_width_rows(experiment)
        instrument_profile = experiment.instrument_profile
        for name in PEAK_PARAMETER_NAMES:
            if name in WIDTH_FIELDS:
                parameters.extend(
                    [
                        prefix + f'microstructure[{phase}].{name}',
                        *_parameter_triplet(getattr(row, name)),
                    ]
                    for phase, row in phase_rows
                )
            elif hasattr(instrument_profile, name):
                parameters.append([
                    prefix + f'instrument_profile.{name}',
                    *_parameter_triplet(getattr(instrument_profile, name)),
                ])
        parameters.extend(
            [
                prefix + 'instrument.' + parameter_name,
                *_parameter_triplet(getattr(experiment.instrument, parameter_name)),
            ]
            for parameter_name in INSTRUMENT_PARAMETER_NAMES
            if hasattr(experiment.instrument, parameter_name)
        )
        parameters.append([
            prefix + 'linked_structure.scale',
            *_parameter_triplet(experiment.linked_structure.scale),
        ])
        background = _as_sequence(experiment.background)
        metadata[prefix + 'background.count'] = len(background)
        for index, point in enumerate(background):
            point_prefix = prefix + f'background.{index}.'
            metadata[point_prefix + 'position'] = float(point.position)
            parameters.append([point_prefix + 'intensity', *_parameter_triplet(point.intensity)])

    return {
        'parameters': parameters,
        'metadata': metadata,
    }


def _structure_snapshot(structure: object) -> dict[str, object]:
    snapshot = _project_snapshot(_StructureProjectView(structure))
    parameters = [
        [path, value, esd]
        for path, value, esd, _free in snapshot['parameters']
        if str(path).startswith('structure.')
    ]
    metadata = {
        key: value for key, value in snapshot['metadata'].items() if key.startswith('structure.')
    }
    return {'parameters': parameters, 'metadata': metadata}


class _StructureProjectView:
    def __init__(self, structure: object) -> None:
        self.structure = structure
        self.analysis = type('_AnalysisView', (), {'fitting_mode': ''})()
        self.experiments: tuple[()] = ()


def _without_absent_uncertainties(rows: list[list[object]]) -> None:
    """The reference program had only 0 for a value whose file states no uncertainty."""
    for row in rows:
        if row[2] == 0:
            assert row[3] is False, 'Only a fixed value of the reference lacks an uncertainty'
            row[2] = None


def _canonical_project_reference() -> dict[str, object]:
    reference = _load_json('crysta_reference.json')
    names = {
        f'structure.atom_sites[{site}].fract_{axis}'
        for site in ('Al1', 'Na1', 'F3')
        for axis in ('y', 'z')
    }
    found = set()
    for row in reference['parameters']:
        if row[0] in names:
            assert row[2] == 0.0001, (
                'the follower mapping must retain the historical uncertainty witness'
            )
            assert row[3] is True, (
                'the follower mapping must retain the historical free-flag witness'
            )
            # The coordinate follows x, so it has the uncertainty of x and no flag of its own.
            row[3] = False
            found.add(row[0])
    assert found == names, (
        'the canonical follower mapping applies to exactly six historical coordinates'
    )
    _without_absent_uncertainties(reference['parameters'])
    return reference


def _reference_structure(*, canonical_followers=False, published=False) -> dict[str, object]:
    reference = (
        _canonical_project_reference()
        if canonical_followers
        else _load_json('crysta_reference.json')
    )
    parameters = [
        [path, value, esd]
        for path, value, esd, _free in reference['parameters']
        if path.startswith('structure.')
    ]
    metadata = {
        key: value for key, value in reference['metadata'].items() if key.startswith('structure.')
    }
    if published:
        block = gemmi.cif.read_file(str(CIF)).sole_block()
        fixed = {
            f'structure.cell.{key}': gemmi.cif.as_number(block.find_value(f'_cell_{key}'))
            for key in CELL_NAMES
        }
        cif_fields = (*SITE_PARAMETER_NAMES[:-1], 'B_iso_or_equiv')
        for row in block.find('_atom_site_', ['label', *cif_fields]):
            for field, token in zip(SITE_PARAMETER_NAMES, list(row)[1:], strict=True):
                fixed[f'structure.atom_sites[{row[0]}].{field}'] = gemmi.cif.as_number(token)
        assert set(fixed) == {path for path, _, _ in parameters}, (
            'The published CIF supplies every cell and atom parameter in the frozen inventory'
        )
        parameters = [[path, fixed[path], None] for path, _, _ in parameters]
    return {'parameters': parameters, 'metadata': metadata}


def _assert_structured_rejection(operation: Callable[[], object]) -> None:
    with pytest.raises(Exception, match=r'.+') as captured:
        operation()
    error = captured.value
    diagnostics = getattr(error, 'diagnostics', None)
    assert diagnostics, 'input rejection must expose non-empty structured diagnostics'
    for diagnostic in diagnostics:
        if isinstance(diagnostic, dict):
            assert diagnostic.get('code')
            assert diagnostic.get('message')
        else:
            assert getattr(diagnostic, 'code', None)
            assert getattr(diagnostic, 'message', None)
    assert getattr(error, 'partial_model', None) is None


def _mutated_project(tmp_path: Path, mutate: Callable[[str], str]) -> Path:
    destination = tmp_path / 'project'
    shutil.copytree(PROJECT, destination)
    structure = destination / 'structures/ncaf.edi'
    structure.write_text(mutate(structure.read_text()))
    return destination


def _mutated_experiment_project(tmp_path: Path, mutate: Callable[[str], str]) -> Path:
    destination = tmp_path / 'project'
    shutil.copytree(PROJECT, destination)
    experiment = destination / 'experiments/wish_1_10.edi'
    experiment.write_text(mutate(experiment.read_text()))
    return destination


def _replace_background_body(text: str, replacement: str) -> str:
    marker = 'loop_\n_background.id\n_background.position\n_background.intensity\n'
    assert marker in text
    return text[: text.index(marker)] + replacement


def _tree_bytes(root: Path) -> dict[str, bytes]:
    return {
        str(path.relative_to(root)): path.read_bytes()
        for path in sorted(root.rglob('*'))
        if path.is_file()
    }


def test_e02_t2_frozen_fixture_and_independent_references_are_locked() -> None:
    text = (PROJECT / 'structures/ncaf.edi').read_text()
    assert canonicalize(text) == text, (
        'the canonical NCAF fixture must keep only its independent x flags'
    )
    for path in PROJECT.rglob('*.edi'):
        assert not re.search(r'\d\((0*\.?0*)\)', path.read_text()), (
            'No value of the fixture states a zero or an empty uncertainty'
        )
    for site in ('Al1', 'Na1', 'F3'):
        row = next(line.split() for line in text.splitlines() if line.startswith(site + ' '))
        assert '(' in row[2], 'cleanup must keep each independent x coordinate free'
        assert '(' not in row[3], 'the dependent y coordinate must be stored bare'
        assert '(' not in row[4], 'the dependent z coordinate must be stored bare'
    for damage in (
        text.replace('Al1 ', 'Other ', 1),
        text + next(line for line in text.splitlines(keepends=True) if line.startswith('Al1 ')),
        text.replace('0.25193(10)', '0.25193', 1),
        text.replace('0.25193 0.25193', '0.25194 0.25193', 1),
    ):
        with pytest.raises(ValueError, match='NCAF'):
            canonicalize(damage)
    manifest = _load_json('manifest.json')
    assert manifest['schema'] == 2
    assert manifest['crysta'] == {
        'loader': 'crysta::load_project',
        'pin': 'e1f0452810006d1dd529f26a26cbcd3ad835f33c',
        'source_path': 'tools/spikes/ncaf_5bank_edi_converged_jorgensen',
    }, ' must lock the independent Crysta oracle source and its renamed loader spelling'
    assert manifest['published_structure'] == {
        'authors': 'G. Courbion and G. Férey',
        'journal': 'Journal of Solid State Chemistry 76 (1988) 426-431',
        'doi': '10.1016/0022-4596(88)90239-3',
        'cod_id': 1000236,
        'cod_revision': 130149,
        'cod_sha256': 'fef30351157a406336d44b35a416bfd848810b54112077b733b0fd7ca6142ae9',
        'source_file': 'published_cod_1000236.cif',
        'source_url': 'https://www.crystallography.net/cod/1000236.cif@130149',
        'role': 'independent published structural-value oracle',
    }
    # File hashes are regression/provenance pins for the migrated schema-2 corpus.  Correctness
    # comes from the separately generated direct-crysta snapshot and published COD values below.
    for relative, expected_hash in manifest['files'].items():
        assert hashlib.sha256((FIXTURE / relative).read_bytes()).hexdigest() == expected_hash
    assert sorted(path.name for path in (PROJECT / 'experiments').glob('*.edi')) == [
        'wish_1_10.edi',
        'wish_2_9.edi',
        'wish_3_8.edi',
        'wish_4_7.edi',
        'wish_5_6.edi',
    ]


def test_e02_t2_project_load_matches_pinned_crysta_loader_parameter_sets(tmp_path: Path) -> None:
    loaded = edi.Project.load(PROJECT)
    actual = _project_snapshot(loaded)
    expected = _canonical_project_reference()
    # The independently compiled pre-hierarchy C++ snapshot carries the JvD-only Lorentz slots as
    # fixed zeros even for pure Jorgensen banks. I15 makes those illegal union members absent from
    # the concrete Python type; derive that exclusion from the reference's own peak selector.
    jvd_only = {f'peak.{name}' for name in PEAK_PARAMETER_NAMES if 'lorentz_gamma_' in name}
    excluded = {
        path
        for path, *_values in expected['parameters']
        if any(
            path == f'experiments[{bank}].{suffix}'
            and expected['metadata'][f'experiments[{bank}].peak.type'] == 'tof-jorgensen'
            for bank in ('wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6')
            for suffix in jvd_only
        )
    }
    assert not {p.replace('.peak.', '.instrument_profile.') for p in excluded} & {
        row[0] for row in actual['parameters']
    }, 'Pure Jorgensen concrete types must omit the JvD-only instrument coefficients'
    current = []
    inactive_widths = set()
    for path, *values in expected['parameters']:
        if path in excluded:
            continue
        if path.partition('.peak.')[2] in TOF_PHASE_FIELDS:
            assert tuple(values) == FIXED_ZERO, (
                'Only frozen fixed-zero sample widths may go inactive'
            )
            inactive_widths.add(path)
            continue
        current.append([path.replace('.peak.', '.instrument_profile.'), *values])
    assert len(inactive_widths) == 20, 'The frozen snapshot must exercise every fixed-zero slot'
    expected['parameters'] = current
    expected['metadata'] = {
        key.replace('.peak.type', '.peak_profile.function').replace(
            '.peak.cutoff_fwhm', '.peak_profile.cutoff_widths'
        ): value.replace('-', '_') if key.endswith('.peak.type') else value
        for key, value in expected['metadata'].items()
    }
    assert actual == expected, (
        'the live Edi load must match the independent pre-hierarchy reference after removing only '
        'reference-proven illegal union members and inactive widths, with canonical followers'
    )
    assert all(linked_width_rows(bank) == [] for bank in loaded.experiments), (
        'The fixed-zero oracle banks must not materialize sample rows'
    )

    active = edi.Project.load(
        _mutated_experiment_project(
            tmp_path, lambda text: replace_legacy_widths(text, GAUSSIAN_TOKENS)
        )
    )
    bank = active.experiments['wish_1_10']
    phase = bank.linked_structure.structure_id
    assert [key for key, _ in linked_width_rows(bank)] == [phase], (
        'The positive width reference must reach the linked phase in the edited bank'
    )
    assert width_triplets(bank.microstructure[phase]) == {
        'size_gauss': WIDTH_TRIPLETS['size_gauss'],
        'strain_gauss': WIDTH_TRIPLETS['strain_gauss'],
        'size_lorentz': FIXED_ZERO,
        'strain_lorentz': FIXED_ZERO,
    }, 'Active Gaussian terms and unused Lorentzian defaults retain their triplets'
    observed = _project_snapshot(active)
    assert {row[0] for row in observed['parameters'] if '.microstructure[' in row[0]} == {
        f'experiments[wish_1_10].microstructure[{phase}].{field}' for field in WIDTH_FIELDS
    }, 'The snapshot must see every width on the edited bank and no rows on the other banks'
    observed['parameters'] = [
        row for row in observed['parameters'] if '.microstructure[' not in row[0]
    ]
    assert observed == expected, (
        'Activating the phase widths must preserve the rest of the frozen oracle'
    )


@pytest.mark.parametrize('method_name', ['from_cif_str', 'from_cif_path'])
def test_e02_t2_cif_and_edi_structures_are_model_equivalent(method_name: str) -> None:
    from_edi = edi.Project.load(PROJECT).structure
    source = CIF.read_text(encoding='utf-8') if method_name == 'from_cif_str' else CIF
    from_cif = getattr(edi.StructureFactory, method_name)(source)
    assert _structure_snapshot(from_edi) == _reference_structure(canonical_followers=True), (
        'the EDI project must retain its frozen physical values with canonical follower metadata'
    )
    assert _structure_snapshot(from_cif) == _reference_structure(published=True), (
        'both CIF entry points must parse the real IUCr NCAF twin into the independent snapshot'
    )


@pytest.mark.parametrize('method_name', ['from_cif_str', 'from_cif_path'])
def test_e02_t2_published_cod_structure_matches_hand_pinned_values(
    method_name: str,
) -> None:
    source = (
        PUBLISHED_CIF.read_text(encoding='utf-8')
        if method_name == 'from_cif_str'
        else PUBLISHED_CIF
    )
    structure = getattr(edi.StructureFactory, method_name)(source)
    assert structure.space_group.name_h_m == 'I 21 3', (
        'COD 1000236 revision 130149 reports space group I 21 3'
    )
    for name, (expected_value, _expected_uncertainty) in PUBLISHED_CELL.items():
        parameter = getattr(structure.cell, name)
        assert float(parameter.value) == pytest.approx(expected_value, abs=1e-12), (
            'cell values must come from COD 1000236 revision 130149',
            name,
        )
        assert parameter.uncertainty_state == ('none', None), (
            'Published COD CIF values import fixed without a standard uncertainty (ADR-0054)',
            name,
        )

    sites = {str(site.id): site for site in _as_sequence(structure.atom_sites)}
    assert set(sites) == set(PUBLISHED_SITES), (
        'the parsed atom labels must equal the published COD 1000236 sites'
    )
    for label, (species, wyckoff, coordinates, occupancy, u_diagonal) in PUBLISHED_SITES.items():
        site = sites[label]
        assert str(site.type_symbol) == species, ('published atom type mismatch', label)
        assert str(site.wyckoff_letter) == wyckoff, ('published Wyckoff letter mismatch', label)
        actual_coordinates = tuple(
            float(getattr(site, name).value) for name in ('fract_x', 'fract_y', 'fract_z')
        )
        assert actual_coordinates == pytest.approx(coordinates, abs=1e-12), (
            'published fractional coordinates must match COD 1000236 revision 130149',
            label,
        )
        assert float(site.occupancy.value) == pytest.approx(occupancy, abs=1e-12), (
            'published site occupancy mismatch',
            label,
        )
        expected_u_eq = sum(u_diagonal) / 3.0
        assert site.adp_type == 'Uani', (
            'ADR-0080 the COD anisotropic U convention must survive import'
        )
        assert float(site.adp_iso.value) == pytest.approx(expected_u_eq, abs=1e-12), (
            'ADR-0080 published anisotropic U diagonals must produce the U-equivalent value',
            label,
        )


def test_e02_t2_truncated_edi_is_rejected_without_partial_model(tmp_path: Path) -> None:
    path = _mutated_project(tmp_path, lambda text: text.rsplit(' ', 1)[0] + '\n')
    _assert_structured_rejection(lambda: edi.Project.load(path))


def test_e02_t2_unknown_edi_block_is_rejected_without_partial_model(tmp_path: Path) -> None:
    path = _mutated_project(tmp_path, lambda text: text + '\ndata_unexpected\n_probe.value 1\n')
    _assert_structured_rejection(lambda: edi.Project.load(path))


def test_e02_t2_non_finite_numeric_is_rejected_without_partial_model(tmp_path: Path) -> None:
    path = _mutated_project(tmp_path, lambda text: text.replace('10.250256', 'nan', 1))
    _assert_structured_rejection(lambda: edi.Project.load(path))


def test_e02_t2_wrong_format_handoff_is_rejected_without_partial_model() -> None:
    _assert_structured_rejection(lambda: edi.Project.load(CIF))


@pytest.mark.parametrize(
    'mutate',
    [
        pytest.param(
            lambda text: text.replace(
                '_peak.type tof-jorgensen', '_peak_profile.function pseudo-voigt', 1
            ),
            id='unknown-peak-selector',
        ),
        pytest.param(
            lambda text: text.replace(
                '_background.type line-segment', '_background.type spline', 1
            ),
            id='unknown-background-selector',
        ),
        pytest.param(
            lambda text: text.replace('_background.type line-segment\n', '', 1),
            id='background-body-without-selector',
        ),
        pytest.param(
            lambda text: text.replace(
                '_background.type line-segment',
                '_background.type line-segment\n_background.order 3',
                1,
            ),
            id='selector-body-mismatch',
        ),
    ],
)
def test_e02_t2_format_discriminator_rejects_unsupported_selector_bodies(
    tmp_path: Path, mutate: Callable[[str], str]
) -> None:
    path = _mutated_experiment_project(tmp_path, mutate)
    _assert_structured_rejection(lambda: edi.Project.load(path))


@pytest.mark.parametrize(
    'replacement',
    [
        pytest.param(
            'loop_\n_background.intensity\n465\n',
            id='intensity-only-loop',
        ),
        pytest.param(
            '_background.position 9162\n_background.intensity 465\n',
            id='scalar-items',
        ),
        pytest.param(
            'loop_\n_background.position\n9162\n\nloop_\n_background.intensity\n465\n',
            id='split-loops',
        ),
    ],
)
def test_e02_t2_line_segment_body_requires_both_columns_in_one_loop(
    tmp_path: Path, replacement: str
) -> None:
    path = _mutated_experiment_project(
        tmp_path, lambda text: _replace_background_body(text, replacement)
    )
    _assert_structured_rejection(lambda: edi.Project.load(path))


@pytest.mark.parametrize('entity', ['structure', 'experiment'])
def test_e02_t2_save_as_rejects_entity_path_traversal_without_escape(
    tmp_path: Path, entity: str
) -> None:
    project = edi.Project.load(PROJECT)
    escape_name = f'escaped-{entity}'
    if entity == 'structure':
        structure = project.structure
        structure.name = f'../../{escape_name}'
        project.structure = structure
    else:
        project.experiments[0].name = f'../../{escape_name}'

    destination = tmp_path / 'saved-project'
    _assert_structured_rejection(lambda: project.save_as(destination))
    assert not destination.exists()
    assert not (tmp_path / f'{escape_name}.edi').exists()


def test_e02_t2_save_as_rejects_duplicate_experiment_names_before_writing(
    tmp_path: Path,
) -> None:
    project = edi.Project.load(PROJECT)
    # Before: admit a duplicate then refuse save. After : refuse at
    # the setter, retain both original ids and leave the destination untouched.
    names = [item.name for item in project.experiments]
    destination = tmp_path / 'saved-project'
    with pytest.raises(ValueError, match=names[0]):
        project.experiments[1].name = names[0]
    assert [item.name for item in project.experiments] == names, (
        ' duplicate experiment rename preserves original membership'
    )
    assert not destination.exists(), ' refused rename cannot publish a project'


def test_e02_t2_late_save_failure_preserves_the_complete_prior_destination(
    tmp_path: Path,
) -> None:
    destination = tmp_path / 'saved-project'
    shutil.copytree(PROJECT, destination)
    before = _tree_bytes(destination)

    project = edi.Project.load(PROJECT)
    structure = project.structure
    structure.space_group.name_h_m = 'P 1'
    project.structure = structure
    project.experiments[1].name = 'x' * 300

    _assert_structured_rejection(lambda: project.save_as(destination))
    assert _tree_bytes(destination) == before
    assert not destination.with_name(destination.name + '.edi-save-staging').exists()
    assert not destination.with_name(destination.name + '.edi-save-previous').exists()
