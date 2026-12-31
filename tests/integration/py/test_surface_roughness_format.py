"""An experiment with a surface roughness is saved in format 7, every other one in format 6."""

import re
from pathlib import Path

import edi
import pytest

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/e04_t1/xray-project'
NUMBER = re.compile(r'^_edi\.schema_version +(\S+)$', re.MULTILINE)
ROUGH = '_surface_roughness.type suortti\n_surface_roughness.suortti_a 0.42()\n'
NEWER = r'(?is)(?=.*newer version)(?=.*_edi\.schema_version 9\b)(?=.*up to 8\b)'


def experiment_file(root):
    (found,) = (root / 'experiments').glob('*.edi')
    return found


def flat_bank(root, number, items):
    """Write an X-ray project on a flat sample whose experiment file states `number`."""
    edi.Project.load(FIXTURE).save_as(root)
    bank = experiment_file(root)
    text = re.sub(r'(?m)^_absorption\.[^\n]*\n', '', bank.read_text())
    text = NUMBER.sub('', text)
    head = re.search(r'(?m)^data_\S*\n', text)
    assert head is not None, 'The fixture is one data block'
    bank.write_text(
        text[: head.end()] + f'_edi.schema_version {number}\n' + items + text[head.end() :]
    )
    return root


def saved(project, root):
    project.save_as(root)
    text = experiment_file(root).read_text()
    return NUMBER.findall(text), text


@pytest.mark.parametrize('stated', ['6', '7'])
@pytest.mark.parametrize(('items', 'number'), [('', '6'), (ROUGH, '7')], ids=['none', 'suortti'])
def test_the_saved_format_follows_the_roughness(tmp_path, stated, items, number):
    project = edi.Project.load(flat_bank(tmp_path / 'input', stated, items))
    numbers, text = saved(project, tmp_path / 'saved')
    assert numbers == [number], (
        'Format 7 is written for a surface roughness only, whatever number the opened file has'
    )
    assert ('_surface_roughness.suortti_a 0.42()' in text) == bool(items), (
        'The roughness of the opened file is saved'
    )
    assert saved(edi.Project.load(tmp_path / 'saved'), tmp_path / 'again') == ([number], text), (
        'Opened and saved again, the file is the same'
    )


def test_the_format_follows_a_roughness_chosen_and_removed(tmp_path):
    project = edi.Project.load(flat_bank(tmp_path / 'input', '6', ''))
    (experiment,) = project.experiments
    experiment.surface_roughness_type = 'suortti'
    assert saved(project, tmp_path / 'on')[0] == ['7'], 'A chosen roughness needs format 7'
    experiment.surface_roughness_type = 'none'
    numbers, text = saved(project, tmp_path / 'off')
    assert numbers == ['6'], 'Without its roughness the file is one that older versions read'
    assert '_surface_roughness.' not in text, 'A roughness taken away leaves no line behind'


@pytest.mark.parametrize('items', ['', ROUGH], ids=['none', 'suortti'])
def test_a_later_format_is_refused_as_a_file_of_a_newer_version(tmp_path, items):
    root = flat_bank(tmp_path / 'input', '9', items)
    with pytest.raises((ValueError, RuntimeError), match=NEWER) as refused:
        edi.Project.load(root)
    assert experiment_file(root).name in str(refused.value), 'The message names the file'
