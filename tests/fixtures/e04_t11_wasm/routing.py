"""Materialize browser routing inputs from the committed native CLI project.

Names and empty/full inventories are deliberate test inputs. Scientific bytes are
copied as inputs, never used as a generated correctness oracle.
"""

import re
import shutil
import sys
from pathlib import Path


def replaced(text, old, new):
    assert text.count(old) == 1, f'The source project has one {old}'
    return text.replace(old, new)


def materialize(target, *, replacement=False):
    root = Path(__file__).resolve().parents[3]
    source = root / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt_start-4/project'
    target = Path(target)
    target.mkdir(parents=True, exist_ok=True)
    for name in ('routing_initial', 'routing_a', 'routing_b'):
        folder = target / name
        shutil.copytree(source, folder)
        marker = folder / 'project.edi'
        text, count = re.subn(
            r'^_metadata.name\s+.*$',
            f'_metadata.name {name}',
            marker.read_text(),
            flags=re.MULTILINE,
        )
        assert count == 1, 'The source project has one name'
        marker.write_text(text)
    if replacement:
        folder = target / 'routing_empty'
        folder.mkdir()
        (folder / 'project.edi').write_text(
            '_edi.schema_version 2\n'
            '_metadata.name routing_empty\n'
            '_metadata.description "A project with no data"\n',
            encoding='utf-8',
        )
    files = target / 'blocks'
    files.mkdir()
    structure = (source / 'structures/lbco.edi').read_text()
    (files / 'structure.edi').write_text(structure)
    (files / 'structure-2.edi').write_text(replaced(structure, 'data_lbco\n', 'data_other\n'))
    experiment = (source / 'experiments/hrpt.edi').read_text()
    # Keep the linked-structure loop pointing at the structure loaded by the browser.
    for number in (1, 2):
        (files / f'experiment-{number}.edi').write_text(
            replaced(experiment, 'data_hrpt\n', f'data_imported_{number}\n')
        )


if __name__ == '__main__':
    materialize(sys.argv[1], replacement='--replacement' in sys.argv[2:])
