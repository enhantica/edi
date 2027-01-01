"""The WISH case of three banks, stopped after the steps its bounded analysis declares.

A fit keeps the reflections it selected at its start, and a calculation afterwards selects them
again. Both select the same ones while no peak's window grows to more than twice its width. The
second step would take the rise rate of one bank through zero at 1.08 Å, just below its points,
where the windows grow without limit. That rate is held, so both programs sum the same peaks.
"""

import re

from tests.conftest import corpus_case_dir

CASE = 'ncaf-wish-3bank-s5'
NAME = 'bounded-project'
HELD_RISE_BANK = 'experiments/wish_2_9.edi'
HELD_RISE = re.compile(r'(?m)^(_peak\.rise_alpha_[01] [^(\s]+)\(\d*\)$')


def project_files(name):
    """The project's files; also what the fit policy compares it with (fit-sites.yml)."""
    if name != NAME:
        return {}
    case = corpus_case_dir(CASE)
    files = {
        f'{folder}/{path.name}': path.read_bytes()
        for folder in ('experiments', 'structures')
        for path in sorted((case / 'project' / folder).glob('*.edi'))
    }
    if (case / 'project/project.edi').is_file():
        files['project.edi'] = (case / 'project/project.edi').read_bytes()
    files['analysis/analysis.edi'] = (case / 'bounded-analysis/analysis.edi').read_bytes()
    text, held = HELD_RISE.subn(r'\1', files[HELD_RISE_BANK].decode())
    assert held == 2, 'Both terms of the rise rate are free in the case and held here'
    files[HELD_RISE_BANK] = text.encode()
    return files


def stage(folder):
    """Write the project into the folder."""
    root = folder / NAME
    for name, content in project_files(NAME).items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_bytes(content)
    return root
