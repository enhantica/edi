# SPDX-License-Identifier: BSD-3-Clause
"""Combined or separate peak widths (edi ADR-0143).

The exact fold, old files, the instrument load and the round trip.
"""

from __future__ import annotations

import math
import re
import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi
import numpy as np
import pytest

DOCS = Path(__file__).parents[1] / 'tests/fixtures/projects'
CW = DOCS / 'pd-neut-cwl_lbco-hrpt/project'  # TCH, one phase with an isotropic size
TOF = DOCS / 'pd-neut-tof_fe_pseudo-voigt/project'  # TOF pseudo-Voigt, one phase
# Berar-Baldinozzi pseudo-Voigt, no microstructure
FREE_MIXING = DOCS / 'pd-neut-cwl_hs-hrpt/project'
TWO_PHASES = DOCS / 'pd-neut-tof_ferrite-austenite-beer/project'
# One of the few examples whose sample broadening is kept apart from the instrument
SEPARATE = DOCS / 'pd-neut-cwl_lamn-3t2/project'

# Size and strain terms with no common factor, so each lands in its own width.
GS, GE, LS, LE = 0.0123, 0.0456, 0.0789, 0.0321


def _copy(tmp_path: Path, source: Path) -> Path:
    target = tmp_path / source.parent.name
    shutil.copytree(source, target)
    return target


def _only(collection):
    (item,) = list(collection)
    return item


def _set_isotropic(experiment, values=(GS, GE, LS, LE)):
    if not list(experiment.microstructure):
        experiment.microstructure.create(
            structure_id=_only(experiment.linked_structures).structure_id
        )
    row = _only(experiment.microstructure)
    row.size_model = 'isotropic'
    row.strain_model = 'isotropic'
    row.size_gauss, row.strain_gauss, row.size_lorentz, row.strain_lorentz = values


WIDTHS = (
    'broad_gauss_u',
    'broad_gauss_v',
    'broad_gauss_w',
    'broad_lorentz_x',
    'broad_lorentz_y',
    'broad_lorentz_z',
    'broad_gauss_sigma_0',
    'broad_gauss_sigma_1',
    'broad_gauss_sigma_2',
    'broad_lorentz_gamma_0',
    'broad_lorentz_gamma_1',
    'broad_lorentz_gamma_2',
)


def _widths(experiment):
    profile = experiment.instrument_profile
    return [getattr(getattr(profile, name, None), 'value', None) for name in WIDTHS]


# An independent check of the fold, written apart from edi and crysta: the TCH width and mixing of
# Thompson, Cox and Hastings (1987), J. Appl. Cryst. 20, 79, at both lines of a Cu doublet and a
# neutron wavelength, over d from just above lambda / 2 to 10 A.
CHECK_WAVELENGTHS = (1.5406, 1.5444, 2.4)


def _tch_width(hg, hl):
    return (
        hg**5
        + 2.69269 * hg**4 * hl
        + 2.42843 * hg**3 * hl**2
        + 4.47163 * hg**2 * hl**3
        + 0.07842 * hg * hl**4
        + hl**5
    ) ** 0.2


def _tch_eta(hl, h):
    r = hl / h
    return 1.36603 * r - 0.47719 * r**2 + 0.11116 * r**3


def _check_cw_profile(before, after):
    """Separate (before plus the sample terms) and combined (after) give one TCH profile."""
    for wavelength in CHECK_WAVELENGTHS:
        theta = np.arcsin(wavelength / (2 * np.linspace(wavelength / 2 * 1.0001, 10.0, 400)))
        tan, sec = np.tan(theta), 1 / np.cos(theta)
        gauss = np.stack([tan**2, tan, np.ones_like(tan)])
        lorentz = np.stack([tan, sec, np.ones_like(tan)])
        separate_g = np.asarray(before[:3]) @ gauss + GS * sec**2 + GE * tan**2
        separate_l = np.asarray(before[3:]) @ lorentz + LS * sec + LE * tan
        combined_g = np.asarray(after[:3]) @ gauss
        combined_l = np.asarray(after[3:]) @ lorentz
        np.testing.assert_allclose(combined_g, separate_g, rtol=1e-13)
        np.testing.assert_allclose(combined_l, separate_l, rtol=1e-13)
        separate_h = _tch_width(np.sqrt(separate_g), separate_l)
        combined_h = _tch_width(np.sqrt(combined_g), combined_l)
        np.testing.assert_allclose(combined_h, separate_h, rtol=1e-13)
        np.testing.assert_allclose(
            _tch_eta(combined_l, combined_h), _tch_eta(separate_l, separate_h), rtol=1e-13
        )


def _check_tof_profile(before, after):
    """The same for TOF: sigma^2 and the Lorentzian FWHM over d, and their TCH width."""
    d = np.linspace(0.3, 6.0, 400)
    gauss = np.stack([np.ones_like(d), d**2, d**4])
    lorentz = np.stack([np.ones_like(d), d, d**2])
    separate_g = np.asarray(before[:3]) @ gauss + GS * d**4 + GE * d**2
    separate_l = np.asarray(before[3:]) @ lorentz + LS * d**2 + LE * d
    combined_g = np.asarray(after[:3]) @ gauss
    combined_l = np.asarray(after[3:]) @ lorentz
    np.testing.assert_allclose(combined_g, separate_g, rtol=1e-13)
    np.testing.assert_allclose(combined_l, separate_l, rtol=1e-13)
    k = math.sqrt(8 * math.log(2))
    separate_h = _tch_width(np.sqrt(separate_g) * k, separate_l)
    np.testing.assert_allclose(
        _tch_width(np.sqrt(combined_g) * k, combined_l), separate_h, rtol=1e-13
    )


def _calculated(project, name):
    project.calculate()
    return np.asarray(project.experiments[name].data.intensity_calc, dtype=float)


def _experiment_file(project_dir: Path) -> Path:
    return _only(sorted((project_dir / 'experiments').glob('*.edi')))


def test_cw_fold_adds_size_and_strain_to_the_caglioti_widths(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, CW)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    peak = experiment.instrument_profile
    peak.broad_lorentz_z = 0.0067  # nonzero, so the check sees Z kept as it was
    u, v, w, x, y, z = (
        peak.broad_gauss_u.value,
        peak.broad_gauss_v.value,
        peak.broad_gauss_w.value,
        peak.broad_lorentz_x.value,
        peak.broad_lorentz_y.value,
        peak.broad_lorentz_z.value,
    )
    before = _calculated(project, experiment.name)
    assert experiment.peak_profile.width_model == 'separate'

    experiment.peak_profile.width_model = 'combined'

    # crysta: H_G^2 = U tan^2 + V tan + W plus Gs sec^2 + Ge tan^2,
    # H_L = X tan + Y sec plus Ls sec + Le tan.
    # sec^2 = 1 + tan^2, so U gains Gs + Ge and W gains Gs; X gains Le and Y gains Ls.
    assert peak.broad_gauss_u.value == pytest.approx(u + GS + GE, rel=1e-15)
    assert peak.broad_gauss_v.value == v
    assert peak.broad_gauss_w.value == pytest.approx(w + GS, rel=1e-15)
    assert peak.broad_lorentz_x.value == pytest.approx(x + LE, rel=1e-15)
    assert peak.broad_lorentz_y.value == pytest.approx(y + LS, rel=1e-15)
    after = tuple(getattr(peak, name).value for name in WIDTHS[:6])
    assert peak.broad_lorentz_z.value == z
    _check_cw_profile((u, v, w, x, y, z), after)
    assert list(experiment.microstructure) == []
    assert experiment.peak_profile.width_model == 'combined'
    np.testing.assert_allclose(_calculated(project, experiment.name), before, rtol=1e-9, atol=1e-9)


def test_tof_fold_adds_size_and_strain_to_sigma_and_gamma(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, TOF)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    peak = experiment.instrument_profile
    s0, s1, s2 = (getattr(peak, name).value for name in WIDTHS[6:9])
    g0, g1, g2 = (getattr(peak, name).value for name in WIDTHS[9:])
    before = _calculated(project, experiment.name)

    experiment.peak_profile.width_model = 'combined'

    # crysta: sigma^2 gains Gs d^4 + Ge d^2 and the Lorentzian FWHM Ls d^2 + Le d.
    assert peak.broad_gauss_sigma_2.value == pytest.approx(s2 + GS, rel=1e-15)
    assert peak.broad_gauss_sigma_1.value == pytest.approx(s1 + GE, rel=1e-15)
    assert peak.broad_lorentz_gamma_2.value == pytest.approx(g2 + LS, rel=1e-15)
    assert peak.broad_lorentz_gamma_1.value == pytest.approx(g1 + LE, rel=1e-15)
    _check_tof_profile(
        (s0, s1, s2, g0, g1, g2), tuple(getattr(peak, name).value for name in WIDTHS[6:])
    )
    np.testing.assert_allclose(_calculated(project, experiment.name), before, rtol=1e-9, atol=1e-9)


def test_a_refined_term_leaves_its_width_refined(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, CW)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    _only(experiment.microstructure).size_lorentz.free = True
    experiment.instrument_profile.broad_lorentz_y.free = False
    experiment.peak_profile.width_model = 'combined'
    assert experiment.instrument_profile.broad_lorentz_y.free


@pytest.mark.parametrize(
    ('source', 'change', 'reason'),
    [
        (
            CW,
            lambda e: (
                _set_isotropic(e, (0, 0, 0, 0)),
                setattr(_only(e.microstructure), 'strain_model', 'stephens'),
            ),
            'stephens strain model',
        ),
        (FREE_MIXING, None, 'own mixing'),
        (TWO_PHASES, None, 'different size or strain'),
    ],
)
def test_a_fold_that_cannot_be_exact_is_refused_and_changes_nothing(
    tmp_path, source, change, reason
):
    project = edi.Project.load(str(_copy(tmp_path, source)))
    experiment = _only(project.experiments)
    if change is not None:
        change(experiment)
    elif source == FREE_MIXING:
        experiment.microstructure.create(
            structure_id=_only(experiment.linked_structures).structure_id,
            size_model='isotropic',
            size_gauss=0.01,
        )
    else:
        first, second = list(experiment.linked_structures)
        experiment.microstructure.create(
            structure_id=first.structure_id, size_model='isotropic', size_lorentz=0.01
        )
        experiment.microstructure.create(
            structure_id=second.structure_id, size_model='isotropic', size_lorentz=0.02
        )
    widths = _widths(experiment)
    rows = len(list(experiment.microstructure))
    with pytest.raises(ValueError, match=reason):
        experiment.peak_profile.width_model = 'combined'
    assert _widths(experiment) == widths
    assert len(list(experiment.microstructure)) == rows
    assert experiment.peak_profile.width_model == 'separate'


def test_old_files_read_separate_with_a_microstructure_else_combined(tmp_path):
    with_microstructure = edi.Project.load(str(_copy(tmp_path, SEPARATE)))
    assert _only(with_microstructure.experiments).peak_profile.width_model == 'separate'
    without = edi.Project.load(str(_copy(tmp_path, FREE_MIXING)))
    assert _only(without.experiments).peak_profile.width_model == 'combined'


def _older(text, x, y):
    """An experiment file as saved below schema 5: no microstructure loop, these TCH X and Y."""
    text = re.sub(r'(?ms)^loop_\n_microstructure\..*?\n\n', '', text)
    text = text.replace('_edi.schema_version 6', '_edi.schema_version 4')
    text = re.sub(
        r'(?m)^_instrument_profile\.broad_lorentz_x .*$',
        f'_instrument_profile.broad_lorentz_x {x}',
        text,
    )
    return re.sub(
        r'(?m)^_instrument_profile\.broad_lorentz_y .*$',
        f'_instrument_profile.broad_lorentz_y {y}',
        text,
    )


@pytest.mark.parametrize('stated', ['', 'combined', 'separate'])
def test_an_older_file_without_a_microstructure_keeps_its_tch_x_and_y(tmp_path, stated):
    # Below schema 5, X and Y were fitted to the sample; without a microstructure loop they are
    # the combined widths, and move to the phase only in a file that states separate widths.
    folder = _copy(tmp_path, CW)
    path = _experiment_file(folder)
    text = _older(path.read_text(encoding='utf-8'), x='0.03', y='0.07')
    if stated:
        text = text.replace(
            '_peak_profile.cutoff_widths',
            f'_peak_profile.width_model {stated}\n_peak_profile.cutoff_widths',
            1,
        )
    path.write_text(text, encoding='utf-8')
    experiment = _only(edi.Project.load(str(folder)).experiments)
    profile = experiment.instrument_profile
    if stated == 'separate':
        assert experiment.peak_profile.width_model == 'separate'
        assert (profile.broad_lorentz_x.value, profile.broad_lorentz_y.value) == (0, 0)
        row = _only(experiment.microstructure)
        assert (row.strain_lorentz.value, row.size_lorentz.value) == (0.03, 0.07)
    else:
        assert experiment.peak_profile.width_model == 'combined'
        assert (profile.broad_lorentz_x.value, profile.broad_lorentz_y.value) == (0.03, 0.07)
        assert list(experiment.microstructure) == []


def _instrument_source(tmp_path: Path) -> Path:
    standard = _only(edi.Project.load(str(_copy(tmp_path, CW))).experiments)
    path = tmp_path / 'standard.irf'
    standard.save_instrument_file(str(path))
    return path


def test_loading_an_instrument_file_makes_the_widths_separate(tmp_path):
    source = _instrument_source(tmp_path)
    sample = edi.ExperimentFactory.from_scratch(
        name='sample', beam_mode='constant wavelength', radiation_probe='neutron'
    )
    assert sample.peak_profile.width_model == 'combined'  # a new experiment
    sample.load_instrument_file(str(source))
    assert sample.peak_profile.width_model == 'separate'
    # Combined again, by choice, with the file's name kept.
    sample.peak_profile.width_model = 'combined'
    assert sample.peak_profile.width_model == 'combined'


@pytest.mark.parametrize('model', ['combined', 'separate'])
def test_the_width_model_round_trips_when_the_file_would_not_say_it(tmp_path, model):
    folder = _copy(tmp_path, CW if model == 'combined' else FREE_MIXING)
    project = edi.Project.load(str(folder))
    experiment = _only(project.experiments)
    if model == 'combined':
        experiment.load_instrument_file(str(_instrument_source(tmp_path / 'source')))
    experiment.peak_profile.width_model = model
    project.save_as(str(tmp_path / 'saved'))
    text = _experiment_file(tmp_path / 'saved').read_text(encoding='utf-8')
    assert f'_peak_profile.width_model {model}\n' in text
    assert (
        _only(edi.Project.load(str(tmp_path / 'saved')).experiments).peak_profile.width_model
        == model
    )


def test_a_file_that_implies_its_model_writes_nothing(tmp_path):
    for source in (CW, FREE_MIXING):
        project = edi.Project.load(str(_copy(tmp_path / source.parent.name, source)))
        project.save_as(str(tmp_path / source.parent.name / 'saved'))
        assert (
            '_peak_profile.width_model'
            not in _experiment_file(tmp_path / source.parent.name / 'saved').read_text()
        )


def test_combined_with_a_microstructure_row_is_refused_at_load(tmp_path):
    folder = _copy(tmp_path, SEPARATE)
    path = _experiment_file(folder)
    text = path.read_text(encoding='utf-8').replace(
        '_peak_profile.function', '_peak_profile.width_model combined\n_peak_profile.function', 1
    )
    path.write_text(text, encoding='utf-8')
    with pytest.raises(Exception, match='width_model is combined'):
        edi.Project.load(str(folder))


def _cli_commands():
    commands = {'python': [sys.executable, '-m', 'edi']}
    extension = find_spec('edi._edi')
    if extension is not None and extension.origin is not None:
        native = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
        if native.is_file():
            commands['native'] = [str(native)]
    return commands


@pytest.mark.parametrize('cli', sorted(_cli_commands()))
def test_the_command_line_instrument_load_switches_to_separate(tmp_path, cli):
    source = _instrument_source(tmp_path / 'source')
    folder = _copy(tmp_path, CW)
    project = edi.Project.load(str(folder))
    experiment = _only(project.experiments)
    experiment.peak_profile.width_model = 'combined'
    project.save_as(str(tmp_path / 'combined'))
    result = subprocess.run(
        [
            *_cli_commands()[cli],
            'instrument',
            'load',
            str(tmp_path / 'combined'),
            experiment.name,
            str(source),
        ],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
    )
    assert result.returncode == 0, result.stderr
    reloaded = _only(edi.Project.load(str(tmp_path / 'combined')).experiments)
    assert reloaded.peak_profile.width_model == 'separate'


def _second_experiment(project, experiment, folder):
    text = _experiment_file(folder).read_text(encoding='utf-8')
    text = text.replace(f'data_{experiment.name}', 'data_second', 1)
    second = edi.ExperimentFactory.from_cif_str(text)
    project.experiments.add(second)
    return second


@pytest.mark.parametrize(
    'width', ['broad_gauss_u', 'broad_gauss_w', 'broad_lorentz_x', 'broad_lorentz_y']
)
def test_a_width_a_constraint_sets_is_refused_and_changes_nothing(tmp_path, width):
    project = edi.Project.load(str(_copy(tmp_path, CW)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    profile = experiment.instrument_profile
    project.analysis.aliases.create(id='target', param=getattr(profile, width))
    project.analysis.aliases.create(id='source', param=profile.broad_gauss_v)
    project.analysis.constraints.create(id='1', expression='target = source')
    before = _widths(experiment)

    with pytest.raises(
        ValueError, match=rf"{width}.*alias 'target'.*would not keep the size and strain"
    ):
        experiment.peak_profile.width_model = 'combined'
    assert _widths(experiment) == before
    assert experiment.peak_profile.width_model == 'separate'


@pytest.mark.parametrize('width', ['broad_gauss_u', 'broad_lorentz_y'])
def test_a_shared_width_is_refused_and_changes_nothing(tmp_path, width):
    folder = _copy(tmp_path, CW)
    project = edi.Project.load(str(folder))
    experiment = _only(project.experiments)
    _second_experiment(project, experiment, folder)
    _set_isotropic(experiment)
    getattr(experiment.instrument_profile, width).shared = True
    before = _widths(experiment)

    with pytest.raises(
        ValueError, match=rf'{width}.*Shared group.*would not keep the size and strain'
    ):
        experiment.peak_profile.width_model = 'combined'
    assert _widths(experiment) == before


def test_a_shared_width_the_fold_leaves_alone_does_not_stop_it(tmp_path):
    folder = _copy(tmp_path, CW)
    project = edi.Project.load(str(folder))
    experiment = _only(project.experiments)
    _second_experiment(project, experiment, folder)
    _set_isotropic(experiment)
    experiment.instrument_profile.broad_gauss_v.shared = True

    experiment.peak_profile.width_model = 'combined'
    assert experiment.peak_profile.width_model == 'combined'


def test_an_older_file_keeps_an_alias_on_its_tch_x(tmp_path):
    # The X an older file fitted stays its combined width, and so does an alias naming it.
    folder = _copy(tmp_path, CW)
    path = _experiment_file(folder)
    path.write_text(_older(path.read_text(encoding='utf-8'), x='0', y='0'), encoding='utf-8')
    analysis = folder / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text(encoding='utf-8').replace(
            'biso_Ba lbco.atom_site.Ba.adp_iso\n',
            'biso_Ba lbco.atom_site.Ba.adp_iso\nx_width hrpt.instrument_profile.broad_lorentz_x\n',
        ),
        encoding='utf-8',
    )
    project = edi.Project.load(str(folder))
    experiment = _only(project.experiments)
    assert experiment.peak_profile.width_model == 'combined'
    alias = next(row for row in project.analysis.aliases if row.id == 'x_width')
    assert alias.parameter_unique_name == 'hrpt.instrument_profile.broad_lorentz_x'
