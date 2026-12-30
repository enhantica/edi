"""Authored Biso and Uiso declarations for the constraint entry points."""

from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.constraint_expressions.project import materialize

LEFT = 'phase.atom_site.Left.adp_iso'
RIGHT = 'phase.atom_site.Right.adp_iso'
ALIASES = [('left_adp', LEFT), ('right_adp', RIGHT)]


def mixed_project(root, expressions=(), *, mixed=True):
    materialize(root, ALIASES, expressions)
    structure = root / 'structures/phase.edi'
    text = structure.read_text().replace('A La ', 'Left La ').replace('B La ', 'Right La ')
    if mixed:
        text = text.replace('Right La a Biso', 'Right La a Uiso').replace('0.3 0.8', '0.3 0.01')
    structure.write_text(text, encoding='ascii')
    return root


def project_files(name):
    if name != 'legacy-mixed-adp':
        return {}
    with TemporaryDirectory() as directory:
        root = mixed_project(Path(directory), ['right_adp = left_adp'])
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }
