"""Hidden  gates for the schema epoch and parameter substrate."""

from __future__ import annotations

import re
from pathlib import Path

import edi
import pytest
from c11_t40_helpers import experiment_path, make_schema_2_project

from conftest import project_record_datetime, tree_bytes_with_normalized_project_metadata
from tests.fixtures.tof_phase_widths import (
    GAUSSIAN_TOKENS,
    LORENTZIAN_TOKENS,
    WIDTH_TRIPLETS,
    linked_width_rows,
    replace_legacy_widths,
    width_triplets,
)


def test_c11_t40_schema_two_is_a_byte_fixed_point_except_last_modified(tmp_path: Path) -> None:
    """The two-load/two-save filesystem round trip belongs in the integration tier."""
    source = make_schema_2_project(tmp_path / 'source')
    experiment = experiment_path(source)
    raw = experiment.read_text(encoding='utf-8')
    widths = {
        'broad_gauss_size': '0.25',
        'broad_gauss_strain': '0.35',
        'broad_lorentz_size': '0.45',
        'broad_lorentz_strain': '0.55',
    }
    for field, value in widths.items():
        raw, count = re.subn(rf'(?m)^_peak\.{field} +\S+$', f'_peak.{field} {value}', raw)
        assert count == 1, 'The legacy input declares each sample width exactly once'
    experiment.write_text(raw, encoding='utf-8')
    first = tmp_path / 'first'
    second = tmp_path / 'second'
    edi.Project.load(source).save_as(first)
    edi.Project.load(first).save_as(second)
    assert tree_bytes_with_normalized_project_metadata(
        first, 'last_modified'
    ) == tree_bytes_with_normalized_project_metadata(second, 'last_modified'), (
        'successive saves must preserve every path and byte except the project record field '
        'whose contract is to advance on every successful save'
    )

    first_record = (first / 'project.edi').read_bytes()
    second_record = (second / 'project.edi').read_bytes()
    assert project_record_datetime(first_record, 'last_modified') < project_record_datetime(
        second_record, 'last_modified'
    ), 'the fixed-point exception is specific: last_modified must advance strictly on re-save'

    all_text = '\n'.join(path.read_text(encoding='utf-8') for path in sorted(first.rglob('*.edi')))
    assert re.findall(r'(?m)^_edi\.schema_version (\S+)$', experiment_path(first).read_text()) == [
        '8'
    ], 'The saved experiment declares schema 8 for its plain-unit microstructure rows'
    reopened = edi.Project.load(first)
    phase = reopened.experiment.linked_structures[0].structure_id
    sample = reopened.experiment.microstructure[phase]
    assert (sample.size_model, sample.strain_model) == ('isotropic', 'isotropic'), (
        'The schema-2 size and strain migrate to the linked phase as isotropic models'
    )
    fields = {
        'broad_gauss_size': 'size_gauss',
        'broad_lorentz_size': 'size_lorentz',
        'broad_gauss_strain': 'strain_gauss',
        'broad_lorentz_strain': 'strain_lorentz',
    }
    for old, value in widths.items():
        field = fields[old]
        assert f'_microstructure.{field}\n' in all_text and f'_peak.{old} ' not in all_text, (
            'Each migrated width is written as a phase-loop column instead of a peak scalar'
        )
        assert getattr(sample, field).value == float(value), (
            'Each migrated phase width retains its exact nonzero value'
        )
    assert not any(
        retired in all_text
        for retired in (
            '_peak.broad_gauss_size_g',
            '_peak.broad_gauss_strain_g',
            '_peak.broad_lorentz_size_l',
            '_peak.broad_lorentz_strain_l',
        )
    ), 'the fixed-point output must not resurrect any retired schema-1 peak spelling'


def _cif(adp_columns: list[tuple[str, str]]) -> str:
    tags = '\n'.join(tag for tag, _value in adp_columns)
    values = ' '.join(value for _tag, value in adp_columns)
    return (
        'data_s14\n'
        "_space_group_name_H-M_alt 'P 1'\n"
        '_cell_length_a 5.0\n'
        '_cell_length_b 5.1\n'
        '_cell_length_c 5.2\n'
        '_cell_angle_alpha 90\n'
        '_cell_angle_beta 91\n'
        '_cell_angle_gamma 92\n\n'
        'loop_\n'
        '_atom_site_label\n'
        '_atom_site_type_symbol\n'
        '_atom_site_fract_x\n'
        '_atom_site_fract_y\n'
        '_atom_site_fract_z\n'
        '_atom_site_occupancy\n'
        f'{tags}\n'
        f'Ca Ca 0.0 0.1 0.2 1.0 {values}\n'
    )


def test_c11_t40_schema_two_refuses_a_retired_peak_tag(tmp_path: Path) -> None:
    source = make_schema_2_project(tmp_path / 'retired')
    path = experiment_path(source)
    text = path.read_text(encoding='utf-8')
    assert text.count('_peak.broad_gauss_size ') == 1, (
        'The legacy-name refusal must replace the original Gaussian size cell'
    )
    assert linked_width_rows(edi.Project.load(source).experiment) == [], (
        'The original schema-two spelling loads as a fixed-zero inactive sample width'
    )
    path.write_text(text.replace('_peak.broad_gauss_size ', '_peak.broad_gauss_size_g '))
    with pytest.raises(edi.IoError, match=r'(?i)broad_gauss_size_g'):
        edi.Project.load(source)


@pytest.mark.parametrize('version', ['0', '7'])
def test_c11_t40_loader_refuses_unsupported_schema_epoch(tmp_path: Path, version: str) -> None:
    source = make_schema_2_project(tmp_path / version)
    path = experiment_path(source)
    original = path.read_text(encoding='utf-8')
    stamped, substitutions = re.subn(
        r'^_edi\.schema_version [23]$',
        f'_edi.schema_version {version}',
        original,
        count=1,
        flags=re.MULTILINE,
    )
    assert substitutions == 1 and stamped != original, (
        'the epoch-refusal vehicle must stamp the experiment datablock the loader validates; '
        'a corpus epoch change must not turn the mutation into a no-op'
    )
    path.write_text(stamped, encoding='utf-8')
    with pytest.raises(edi.IoError, match=rf'(?i)(schema|version).*{version}'):
        edi.Project.load(source)


@pytest.mark.parametrize('version', ['4', '5'])
def test_c34_t26_loader_accepts_computed_column_schema_epoch(tmp_path: Path, version: str) -> None:
    source = make_schema_2_project(tmp_path / f'schema-{version}')
    path = experiment_path(source)
    original = path.read_text(encoding='utf-8')
    stamped, substitutions = re.subn(
        r'^_edi\.schema_version [23]$',
        f'_edi.schema_version {version}',
        original,
        count=1,
        flags=re.MULTILINE,
    )
    assert substitutions == 1, 'Epoch acceptance must exercise the experiment file'
    widths = GAUSSIAN_TOKENS | LORENTZIAN_TOKENS
    if version == '4':
        path.write_text(replace_legacy_widths(stamped, widths))
        experiment = edi.Project.load(source).experiment
        phase = experiment.linked_structure.structure_id
        assert width_triplets(experiment.microstructure[phase]) == WIDTH_TRIPLETS, (
            'Schema four accepts all four legacy scalar widths with their saved state'
        )
    else:
        path.write_text(replace_legacy_widths(stamped, dict.fromkeys(widths)))
        assert linked_width_rows(edi.Project.load(source).experiment) == [], (
            'Schema five loads without an optional width row or computed categories'
        )
        path.write_text(stamped)
        with pytest.raises(edi.IoError, match=r'_peak\.broad_lorentz_size.*schema 5'):
            edi.Project.load(source)
