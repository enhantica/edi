"""A two-phase scan whose only file says nothing about the second phase."""

from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.multiphase import support

CASE = 'unmeasured-phase-scan'


def materialize(root):
    support.write_project(root)
    beta = root / 'structures/beta.edi'
    beta.write_text(beta.read_text() + 'Y a Gd Biso 0.23 0.31 0.47 0.35 0.8\n', newline='\n')
    # Bragg's law puts alpha's (001) at 20.6 degrees. The nearest reflections of beta, at 19.3 and
    # 24.8 degrees, are further away than five widths of 0.1: these points say nothing about it.
    counts = (10, 40, 95, 140, 100, 35, 12, 2)
    points = ''.join(f'{20.3 + 0.1 * i:.1f} {count} 1\n' for i, count in enumerate(counts))
    pattern = root / 'experiments/pattern.edi'
    head, marker, _ = pattern.read_text().partition('_data.intensity_meas_su\n')
    head = head.replace('alpha 2.75\n', 'alpha 2.750(30)\n').replace(
        'beta 0.375\n', 'beta 0.375()\n'
    )
    assert '2.750(30)' in head, 'The scale of alpha is free and has an s.u.'
    assert '0.375()' in head, 'The scale of beta is free and has no s.u.'
    pattern.write_text(head + marker + points, newline='\n')
    (root / 'scan').mkdir()
    (root / 'scan/one.xy').write_text(points, newline='\n')
    settings = root / 'analysis/analysis.edi'
    settings.write_text(
        settings.read_text()
        + '_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n'
        + '_sequential_fit.file_pattern *.xy\n_sequential_fit.template_file one.xy\n',
        newline='\n',
    )
    return root


def project_files(case):
    if case != CASE:
        return {}
    with TemporaryDirectory() as work:
        root = materialize(Path(work) / case)
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }
