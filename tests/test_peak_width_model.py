# SPDX-License-Identifier: BSD-3-Clause
"""Combined or separate peak widths (edi ADR-0143).

The exact fold, old files, the instrument load and the round trip.
"""

from __future__ import annotations

import math
import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi
import numpy as np
import pytest

DOCS = Path(__file__).parents[1] / 'docs/user/cli'
CW = DOCS / 'pd-neut-cwl_lbco-hrpt/project'  # TCH, one phase with an isotropic size
TOF = DOCS / 'pd-neut-tof_fe_pseudo-voigt/project'  # TOF pseudo-Voigt, one phase
# Berar-Baldinozzi pseudo-Voigt, no microstructure
FREE_MIXING = DOCS / 'pd-neut-cwl_hs-hrpt/project'
TWO_PHASES = DOCS / 'pd-neut-tof_ferrite-austenite-beer/project'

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
    row = _only(experiment.microstructure)
    row.size_model = 'isotropic'
    row.strain_model = 'isotropic'
    row.size_gauss, row.strain_gauss, row.size_lorentz, row.strain_lorentz = values


def _calculated(project, name):
    project.calculate()
    return np.asarray(project.experiments[name].data.intensity_calc, dtype=float)


def _experiment_file(project_dir: Path) -> Path:
    return _only(sorted((project_dir / 'experiments').glob('*.edi')))


def test_cw_fold_adds_size_and_strain_to_the_caglioti_widths(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, CW)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    peak = experiment.peak
    u, v, w, x, y = (
        peak.broad_gauss_u.value,
        peak.broad_gauss_v.value,
        peak.broad_gauss_w.value,
        peak.broad_lorentz_x.value,
        peak.broad_lorentz_y.value,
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
    for theta in np.radians([5.0, 30.0, 60.0, 80.0]):
        tan, sec = math.tan(theta), 1 / math.cos(theta)
        separate_g = u * tan**2 + v * tan + w + GS * sec**2 + GE * tan**2
        combined_g = peak.broad_gauss_u.value * tan**2 + v * tan + peak.broad_gauss_w.value
        assert combined_g == pytest.approx(separate_g, rel=1e-14)
        separate_l = x * tan + y * sec + LS * sec + LE * tan
        combined_l = peak.broad_lorentz_x.value * tan + peak.broad_lorentz_y.value * sec
        assert combined_l == pytest.approx(separate_l, rel=1e-14)
    assert list(experiment.microstructure) == []
    assert experiment.peak_profile.width_model == 'combined'
    np.testing.assert_allclose(_calculated(project, experiment.name), before, rtol=1e-9, atol=1e-9)


def test_tof_fold_adds_size_and_strain_to_sigma_and_gamma(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, TOF)))
    experiment = _only(project.experiments)
    _set_isotropic(experiment)
    peak = experiment.peak
    s1, s2 = peak.broad_gauss_sigma_1.value, peak.broad_gauss_sigma_2.value
    g1, g2 = peak.broad_lorentz_gamma_1.value, peak.broad_lorentz_gamma_2.value
    before = _calculated(project, experiment.name)

    experiment.peak_profile.width_model = 'combined'

    # crysta: sigma^2 gains Gs d^4 + Ge d^2 and the Lorentzian FWHM Ls d^2 + Le d.
    assert peak.broad_gauss_sigma_2.value == pytest.approx(s2 + GS, rel=1e-15)
    assert peak.broad_gauss_sigma_1.value == pytest.approx(s1 + GE, rel=1e-15)
    assert peak.broad_lorentz_gamma_2.value == pytest.approx(g2 + LS, rel=1e-15)
    assert peak.broad_lorentz_gamma_1.value == pytest.approx(g1 + LE, rel=1e-15)
    np.testing.assert_allclose(_calculated(project, experiment.name), before, rtol=1e-9, atol=1e-9)


def test_a_refined_term_leaves_its_width_refined(tmp_path):
    project = edi.Project.load(str(_copy(tmp_path, CW)))
    experiment = _only(project.experiments)
    assert _only(experiment.microstructure).size_lorentz.free
    experiment.peak.broad_lorentz_y.free = False
    experiment.peak_profile.width_model = 'combined'
    assert experiment.peak.broad_lorentz_y.free


@pytest.mark.parametrize(
    ('source', 'change', 'reason'),
    [
        (
            CW,
            lambda e: setattr(_only(e.microstructure), 'strain_model', 'stephens'),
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
    widths = [p.value for p in experiment.peak.parameters()]
    rows = len(list(experiment.microstructure))
    with pytest.raises(ValueError, match=reason):
        experiment.peak_profile.width_model = 'combined'
    assert [p.value for p in experiment.peak.parameters()] == widths
    assert len(list(experiment.microstructure)) == rows
    assert experiment.peak_profile.width_model == 'separate'


def test_old_files_read_separate_with_a_microstructure_else_combined(tmp_path):
    with_microstructure = edi.Project.load(str(_copy(tmp_path, CW)))
    assert _only(with_microstructure.experiments).peak_profile.width_model == 'separate'
    without = edi.Project.load(str(_copy(tmp_path, FREE_MIXING)))
    assert _only(without.experiments).peak_profile.width_model == 'combined'


def test_an_older_file_without_a_microstructure_keeps_its_tch_x_and_y(tmp_path):
    # Below schema 5, X and Y were fitted to the sample; without a microstructure loop they are
    # the combined widths.
    folder = _copy(tmp_path, CW)
    path = _experiment_file(folder)
    lines = path.read_text(encoding='utf-8').splitlines()
    start = lines.index('_microstructure.structure_id') - 1
    end = next(i for i in range(start + 1, len(lines)) if not lines[i])
    del lines[start:end]
    text = '\n'.join(lines) + '\n'
    text = text.replace('_edi.schema_version 6', '_edi.schema_version 4')
    text = text.replace(
        '_instrument_profile.broad_lorentz_x 0\n', '_instrument_profile.broad_lorentz_x 0.03\n'
    )
    text = text.replace(
        '_instrument_profile.broad_lorentz_y 0\n', '_instrument_profile.broad_lorentz_y 0.07\n'
    )
    path.write_text(text, encoding='utf-8')
    experiment = _only(edi.Project.load(str(folder)).experiments)
    assert experiment.peak_profile.width_model == 'combined'
    assert experiment.peak.broad_lorentz_x.value == 0.03
    assert experiment.peak.broad_lorentz_y.value == 0.07
    assert list(experiment.microstructure) == []


def _instrument_source(tmp_path: Path) -> Path:
    standard = _only(edi.Project.load(str(_copy(tmp_path, FREE_MIXING))).experiments)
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
    folder = _copy(tmp_path, FREE_MIXING)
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
    folder = _copy(tmp_path, CW)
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
    folder = _copy(tmp_path, FREE_MIXING)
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
