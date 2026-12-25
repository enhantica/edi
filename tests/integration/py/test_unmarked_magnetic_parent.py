"""A magnetic parent that does not hold its child, in a file without that mark (ADR-0078).

Versions up to 26.20 saved such files. The parent P n m a without a centring cannot hold the
half-cell translations with time reversal of the child P_c n m a (type IV, BNS 62.452).
"""

import re
import shutil
import warnings
from pathlib import Path

import edi
import pytest

SOURCE = Path(__file__).resolve().parents[3] / 'tests/fixtures/magnetic_type_iv/gui'
MARK = '_parent_space_group.derived true\n'
KEPT = 'does not hold the magnetic operations. It is kept'


def project_with(tmp_path, fixture, mark):
    root = tmp_path / 'project'
    shutil.copytree(SOURCE / fixture, root)
    parent = root / 'structures/parent.edi'
    text = parent.read_text()
    assert text.count(MARK) == 1, 'The fixture states once that its parent was worked out'
    parent.write_text(text.replace(MARK, mark))
    return root


def loaded(root):
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        project = edi.Project.load(root)
    return project, [str(each.message) for each in caught if KEPT in str(each.message)]


@pytest.mark.parametrize('fixture', ['type-iv', 'unverified'])
def test_a_file_without_the_mark_opens_and_is_saved_with_it(tmp_path, fixture):
    project, messages = loaded(project_with(tmp_path, fixture, ''))
    assert len(messages) == 1, 'One warning says that the parent does not hold the operations'
    assert 'P n m a' in messages[0], 'The warning names the parent space group'
    project.save_as(tmp_path / 'saved')
    text = (tmp_path / 'saved/structures/parent.edi').read_text()
    assert re.search(r'^_parent_space_group\.derived\s+true$', text, re.MULTILINE), (
        'The save marks the parent as worked out'
    )
    assert loaded(tmp_path / 'saved')[1] == [], 'The marked file opens without the warning'


def test_a_file_with_the_mark_opens_without_the_warning(tmp_path):
    assert loaded(project_with(tmp_path, 'type-iv', MARK))[1] == [], 'A marked parent is no news'


def test_a_parent_declared_as_true_parent_is_refused(tmp_path):
    root = project_with(tmp_path, 'type-iv', MARK.replace('true', 'false'))
    with pytest.raises(edi.IoError, match='parent'):
        edi.Project.load(root)
