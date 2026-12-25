# SPDX-License-Identifier: BSD-3-Clause
"""The command line's --output looks for a stopped save again when it puts the result there."""

from pathlib import Path

import pytest
from edi import __main__ as cli


def stopped_save(target: Path) -> Path:
    holder = target.parent / f'.{target.name}.crysta-save-1'
    (holder / 'previous').mkdir(parents=True)
    (holder / 'previous' / 'project.edi').write_text('the earlier project')
    (holder / 'journal').write_text(f'crysta-folder-swap\nswapping\n{target.name}\n')
    return holder


def folders(root: Path) -> tuple[Path, Path]:
    """The project the command read and its finished result beside it."""
    made = root / 'source', root / 'staged'
    for folder, text in zip(made, ('the input', 'the new result'), strict=True):
        folder.mkdir()
        (folder / 'project.edi').write_text(text)
    return made


def tree(folder: Path) -> list:
    return sorted(
        (str(item.relative_to(folder)), item.read_bytes() if item.is_file() else b'')
        for item in folder.rglob('*')
    )


def test_a_save_stopped_after_the_first_look_is_refused_at_publication(tmp_path):
    target = tmp_path / 'out'
    cli._check_output(str(target), str(tmp_path / 'elsewhere'))
    source, staged = folders(tmp_path)
    stopped_save(target)
    before = tree(tmp_path)
    with pytest.raises(ValueError, match='a save was stopped there'):
        cli._publish(staged, str(target), str(source))
    assert tree(tmp_path) == before, 'A refused result changes nothing on the disk'
    assert not target.exists(), 'The name of the stopped save stays free for its recovery'


def test_a_free_name_takes_the_result(tmp_path):
    source, staged = folders(tmp_path)
    cli._publish(staged, str(tmp_path / 'out'), str(source))
    assert (tmp_path / 'out' / 'project.edi').read_text() == 'the new result', (
        'The result stands under the name asked for'
    )
    assert not staged.exists(), 'The result is moved, not copied'
