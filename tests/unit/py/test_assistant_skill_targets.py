# SPDX-License-Identifier: BSD-3-Clause
import importlib.util
import shutil
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location(
    'skill_targets', ROOT / 'tools/checks/assistant_skill_targets.py'
)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


@pytest.fixture(scope='module')
def built_controls():
    return frozenset(MODULE.line_names(ROOT))


def test_bundled_targets_exist(built_controls):
    assert (
        MODULE.check_targets(ROOT / 'data/assistant/skills', ROOT / 'app/qml', built_controls)
        == []
    ), (
        'All bundled skill targets must exist in the current app.',
        'Bundled targets exist.',
    )


def test_skill_naming_a_missing_element_is_rejected(tmp_path, built_controls):
    skills = tmp_path / 'skills'
    shutil.copytree(ROOT / 'data/assistant/skills', skills)
    guide = skills / 'project-assistance/SKILL.md'
    with guide.open('a') as stream:
        stream.write('\nClick `ui:missing.assistant.control`.\n')
    errors = MODULE.check_targets(skills, ROOT / 'app/qml', built_controls)
    assert any('missing.assistant.control' in error for error in errors), (
        'Skill naming a missing element is rejected.'
    )


def test_removing_a_real_control_is_rejected(tmp_path, built_controls):
    qml = tmp_path / 'qml'
    shutil.copytree(ROOT / 'app/qml', qml)
    original = qml / 'Pages/Experiment/ExperimentsGroup.qml'
    text = original.read_text()
    assert 'objectName: "experiments.create"' in text, 'Removing a real control is rejected.'
    original.write_text(
        text.replace('objectName: "experiments.create"', 'objectName: "renamed.create"')
    )
    errors = MODULE.check_targets(ROOT / 'data/assistant/skills', qml, built_controls)
    assert any('experiments.create' in error for error in errors), (
        'Removing a real control is rejected.'
    )


def test_file_cell_route_is_rejected(tmp_path):
    qml = tmp_path / 'qml'
    qml.mkdir()
    (qml / 'DatasetFile.qml').write_text('Item {\nobjectName: "datasets.file.0"\n}\n')
    for guide, body in (
        ('retired', 'Click experiments.file.0 to load data.'),
        ('current', 'Inspect ui:datasets.file.0 for the loaded dataset filename.'),
    ):
        folder = tmp_path / guide
        folder.mkdir()
        (folder / 'SKILL.md').write_text(body)
    assert MODULE.check_targets(tmp_path, qml) == [
        'retired: retired experiment file-cell route'
    ], 'The checker refuses the retired action and accepts the current dataset filename.'
