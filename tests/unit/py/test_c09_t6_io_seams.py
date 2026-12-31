"""gates for JvD, absorption, and total bank-name I/O seams."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

from conftest import corpus_case_dir
from tests.fixtures.tof_phase_widths import (
    FIXED_ZERO,
    GAUSSIAN_TOKENS,
    LORENTZIAN_TOKENS,
    WIDTH_TRIPLETS,
    linked_width_rows,
    replace_legacy_widths,
    width_triplets,
)

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/c09_t6_ncaf_5bank_absorption'
PROJECT = corpus_case_dir('ncaf-wish-3bank-s5') / 'project'
KEY_ABSENT = FIXTURE / 'key_absent_project'
TYPE_NONE = FIXTURE / 'type_none_project'
LORENTZ_TAGS = (
    '_instrument_profile.broad_lorentz_gamma_0',
    '_instrument_profile.broad_lorentz_gamma_1',
    '_instrument_profile.broad_lorentz_gamma_2',
    '_peak.broad_lorentz_size',
    '_peak.broad_lorentz_strain',
)


def _triplet(parameter: object) -> tuple[float, float | None, bool]:
    return (float(parameter.value), parameter.uncertainty, bool(parameter.free))


def _tree_bytes(root: Path) -> dict[str, bytes]:
    return {
        str(path.relative_to(root)): path.read_bytes()
        for path in sorted(root.rglob('*'))
        if path.is_file()
    }


def _copy_with_replacement(
    tmp_path: Path,
    *,
    source: Path = PROJECT,
    experiment: str = 'wish_2_9',
    old: str,
    new: str,
) -> Path:
    destination = tmp_path / 'project'
    shutil.copytree(source, destination)
    path = destination / 'experiments' / f'{experiment}.edi'
    text = path.read_text(encoding='utf-8')
    assert text.count(old) == 1, 'The fixture edit must reach exactly one original experiment cell'
    path.write_text(text.replace(old, new), encoding='utf-8')
    return destination


def test_c09_t6_jvd_and_absorption_load_with_nontrivial_parameter_states(tmp_path: Path) -> None:
    project = edi.Project.load(PROJECT)
    assert [experiment.name for experiment in project.experiments] == [
        'wish_2_9',
        'wish_4_7',
        'wish_5_6',
    ]
    for experiment in project.experiments:
        assert (
            experiment.peak_profile.function == edi.PeakProfileTypeEnum.TOF_JORGENSEN_VON_DREELE
        ), 'the JVD project must retain its exact peak selector'
        assert experiment.absorption.type == 'cylinder'
        assert experiment.absorption.abscor1 is not None
        assert not hasattr(experiment.absorption, 'abscor2'), (
            'The retired absorption coefficient is absent after project loading'
        )
        assert experiment.absorption.mu_r is None, (
            'TOF absorption loading does not invent a cylinder mu R value'
        )
        for field in (
            'broad_lorentz_gamma_0',
            'broad_lorentz_gamma_1',
            'broad_lorentz_gamma_2',
        ):
            assert getattr(experiment.instrument_profile, field) is not None

        assert linked_width_rows(experiment) == [], (
            'Fixed-zero sample terms in the archived banks must stay inactive without a phase row'
        )

    wish_2, wish_4, wish_5 = project.experiments
    assert _triplet(wish_2.instrument_profile.broad_lorentz_gamma_1) == (
        1.6846,
        pytest.approx(0.001),
        True,
    )
    assert _triplet(wish_4.instrument_profile.broad_lorentz_gamma_1) == (0.0, None, False)
    assert _triplet(wish_5.instrument_profile.broad_lorentz_gamma_1) == (0.0019, None, False)
    assert all(
        _triplet(experiment.absorption.abscor1) == (0.0, 1.0, True)
        for experiment in project.experiments
    )

    active = tmp_path / 'active'
    shutil.copytree(PROJECT, active)
    path = active / 'experiments/wish_2_9.edi'
    path.write_text(replace_legacy_widths(path.read_text(), GAUSSIAN_TOKENS | LORENTZIAN_TOKENS))
    loaded = edi.Project.load(active)
    bank = loaded.experiments['wish_2_9']
    phase = bank.linked_structure.structure_id
    assert [key for key, _ in linked_width_rows(bank)] == [phase], (
        'The active bank must carry exactly one width row under its declared link'
    )
    assert width_triplets(bank.microstructure[phase]) == WIDTH_TRIPLETS, (
        'The migrated widths retain distinct values, uncertainties and fixed or free flags'
    )
    for other in ('wish_4_7', 'wish_5_6'):
        assert linked_width_rows(loaded.experiments[other]) == [], (
            'Activating one bank leaves the other linked banks inactive'
        )
    current = tmp_path / 'current'
    loaded.save_as(current)
    reopened = edi.Project.load(current)
    bank = reopened.experiments['wish_2_9']
    assert bank.linked_structure.structure_id == phase, (
        'The canonical reader preserves the link ID'
    )
    assert width_triplets(bank.microstructure[phase]) == WIDTH_TRIPLETS, (
        'The canonical reader preserves the same four width triplets, including free zero strain'
    )
    assert all(
        linked_width_rows(reopened.experiments[other]) == [] for other in ('wish_4_7', 'wish_5_6')
    ), 'The canonical reader leaves the fixed-zero banks inactive'


@pytest.mark.parametrize(
    'tag', LORENTZ_TAGS, ids=lambda value: value.replace('instrument_profile.', 'peak.')
)
def test_c09_t6_jvd_requires_each_lorentzian_field(tmp_path: Path, tag: str) -> None:
    source = PROJECT / 'experiments/wish_2_9.edi'
    line = next(
        line
        for line in source.read_text(encoding='utf-8').splitlines()
        if line.startswith(tag.replace('_instrument_profile.', '_peak.') + ' ')
    )
    malformed = _copy_with_replacement(tmp_path, old=line + '\n', new='')
    if tag.startswith('_peak.'):
        # Schema two accepts the omitted zero scalar. Later epochs use the named phase loop.
        field = tag.removeprefix('_peak.broad_lorentz_') + '_lorentz'
        inactive = edi.Project.load(malformed)
        bank = inactive.experiments['wish_2_9']
        assert linked_width_rows(bank) == [], (
            'Omitting an inactive legacy sample scalar must leave the bank inactive'
        )
        edited = malformed / 'experiments/wish_2_9.edi'
        text = edited.read_text()
        assert tag not in text, 'The legacy omission must reach the named sample scalar'
        edited.write_text(replace_legacy_widths(text, {'broad_gauss_size': '2.50(3)'}))
        legacy = edi.Project.load(malformed).experiments['wish_2_9']
        phase = legacy.linked_structure.structure_id
        states = width_triplets(legacy.microstructure[phase])
        assert (
            states[field] == FIXED_ZERO and states['size_gauss'] == WIDTH_TRIPLETS['size_gauss']
        ), 'The legacy linked row keeps the active width and defaults the omitted scalar'

        current = tmp_path / 'current'
        inactive.save_as(current)
        path = current / edited.relative_to(malformed)
        text = path.read_text()
        assert '_edi.schema_version 6' in text and '_microstructure.' not in text, (
            'Saving the inactive legacy bank writes schema six without a sample row'
        )
        text += (
            '\nloop_\n_microstructure.structure_id\n_microstructure.size_model\n'
            f'_microstructure.size_gauss\n{phase} isotropic 2.50(3)\n'
        )
        path.write_text(text)
        bank = edi.Project.load(current).experiments['wish_2_9']
        assert bank.linked_structure.structure_id == phase, (
            'The canonical row uses the same link ID'
        )
        assert width_triplets(bank.microstructure[phase]) == states, (
            'The sparse schema-six row preserves the active width and fixed-zero defaults'
        )
        path.write_text(
            text.replace('_edi.schema_version 6\n', f'_edi.schema_version 6\n{line}\n', 1)
        )
        with pytest.raises(edi.IoError, match=tag.replace('.', r'\.')):
            edi.Project.load(current)
        return
    with pytest.raises(edi.IoError) as captured:
        edi.Project.load(malformed)
    assert tag in str(captured.value), (
        'the diagnostic must identify the missing required JvD field'
    )


def test_c09_t6_pure_jorgensen_rejects_mixed_lorentzian_body(tmp_path: Path) -> None:
    source = TYPE_NONE
    malformed = _copy_with_replacement(
        tmp_path,
        source=source,
        experiment='wish_5_6',
        old='_peak.type tof-jorgensen\n',
        new='_peak.broad_lorentz_gamma_0 1.25\n_peak.type tof-jorgensen\n',
    )
    with pytest.raises(edi.IoError, match=r'missing required tag .*broad_lorentz_gamma_1'):
        edi.Project.load(malformed)

    path = malformed / 'experiments/wish_5_6.edi'
    text = path.read_text()
    partial = '_peak.broad_lorentz_gamma_0 1.25\n'
    assert text.count(partial) == 1, 'The completed body must build on the partial Lorentz input'
    complete = text.replace(
        partial,
        '_peak.broad_lorentz_gamma_0 1.25(2)\n'
        '_peak.broad_lorentz_gamma_1 0\n_peak.broad_lorentz_gamma_2 0\n',
    )
    path.write_text(complete)
    with pytest.warns(UserWarning, match=r'broad_lorentz_gamma_0 cannot be fitted.*loaded fixed'):
        pure = edi.Project.load(malformed)
    assert pure.experiment.peak_profile.function == edi.PeakProfileTypeEnum.TOF_JORGENSEN, (
        'The complete body reaches the selected pure family'
    )
    assert not hasattr(pure.experiment.instrument_profile, 'broad_lorentz_gamma_0'), (
        'Pure Jorgensen cannot expose the Lorentz fit direction'
    )
    selector = '_peak.type tof-jorgensen\n'
    assert complete.count(selector) == 1, (
        'The positive family control changes exactly one selector'
    )
    path.write_text(complete.replace(selector, '_peak.type tof-jorgensen-von-dreele\n'))
    jvd = edi.Project.load(malformed)
    assert _triplet(jvd.experiment.instrument_profile.broad_lorentz_gamma_0) == (
        1.25,
        0.02,
        True,
    ), 'The same complete Lorentz input is active and free in its native JvD family'


def test_c09_t6_unknown_peak_selector_names_registration_contract(tmp_path: Path) -> None:
    malformed = _copy_with_replacement(
        tmp_path,
        experiment='wish_5_6',
        old='_peak.type tof-jorgensen-von-dreele',
        new='_peak_profile.function unknown-profile',
    )
    with pytest.raises(edi.IoError) as captured:
        edi.Project.load(malformed)
    message = str(captured.value)
    assert 'unknown-profile' in message, 'the refusal must name the rejected selector token'
    assert 'registered profile token' in message, (
        'the refusal must explain that accepted selectors come from live registration'
    )


@pytest.mark.parametrize('name', ['wish.bad', 'wish[bad', 'wish]bad'])
def test_c09_t6_reserved_bank_delimiters_fail_before_writer_touch(
    tmp_path: Path,
    name: str,
) -> None:
    project = edi.Project.load(KEY_ABSENT)
    project.experiments[0].name = name
    destination = tmp_path / 'must-not-exist'
    with pytest.raises(edi.IoError, match=r'(?i)(unsafe|reserved|delimiter|name)'):
        project.save_as(destination)
    assert not destination.exists()


def test_c09_t6_nontrivial_prefix_names_remain_distinct_on_round_trip(tmp_path: Path) -> None:
    project = edi.Project.load(KEY_ABSENT)
    second = edi.Project.load(KEY_ABSENT).experiment
    second.name = 'wish_5_60'
    project.experiments.add(second)
    destination = tmp_path / 'saved'
    project.save_as(destination)
    restored = edi.Project.load(destination)
    assert [experiment.name for experiment in restored.experiments] == ['wish_5_6', 'wish_5_60']
