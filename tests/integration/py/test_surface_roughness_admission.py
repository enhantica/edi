"""Surface roughness is a correction for X-ray powder data; a neutron experiment takes none."""

import re
import shutil
from pathlib import Path

import edi
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures/e04_t1'
MODELS = ('suortti', 'pitschke')
REFUSED = r'(?i)surface roughness.*(x-ray|neutron)'


def flat_bank(root, probe):
    """Return a project folder whose only powder bank is flat and was measured with `probe`."""
    shutil.copytree(FIXTURES / ('xray-project' if probe == 'xray' else 'editable-project'), root)
    (bank,) = (root / 'experiments').glob('*.edi')
    text = re.sub(r'(?m)^_absorption\.[^\n]*\n', '', bank.read_text())
    assert text.count(f'_experiment_type.radiation_probe {probe}\n') == 1, (
        f'The fixture is a {probe} bank'
    )
    bank.write_text(text)
    return root


def experiment_of(project):
    assert len(project.experiments) == 1, 'The fixture has one experiment'
    return project.experiments[0]


@pytest.mark.parametrize('model', MODELS)
def test_neutron_experiment_refuses_a_model(tmp_path, model):
    project = edi.Project.load(flat_bank(tmp_path / 'project', 'neutron'))
    experiment = experiment_of(project)
    with pytest.raises(ValueError, match=REFUSED):
        experiment.surface_roughness_type = model
    assert experiment.surface_roughness_type == 'none', 'A refused model changes nothing'
    experiment.surface_roughness_type = 'none'
    project.save_as(tmp_path / 'saved')
    (saved,) = (tmp_path / 'saved/experiments').glob('*.edi')
    assert '_surface_roughness.' not in saved.read_text(), (
        'A neutron experiment is saved without roughness items'
    )


@pytest.mark.parametrize('model', MODELS)
def test_file_with_a_model_opens_for_xrays_only(tmp_path, model):
    items = (
        f'\n_surface_roughness.type {model}\n'
        f'_surface_roughness.{model}_a 0\n_surface_roughness.{model}_b 0\n'
    )
    for probe in ('xray', 'neutron'):
        root = flat_bank(tmp_path / probe, probe)
        (bank,) = (root / 'experiments').glob('*.edi')
        bank.write_text(bank.read_text() + items)
        if probe == 'xray':
            assert experiment_of(edi.Project.load(root)).surface_roughness_type == model, (
                'An X-ray experiment keeps the model of its file'
            )
        else:
            with pytest.raises((ValueError, RuntimeError), match=REFUSED):
                edi.Project.load(root)
