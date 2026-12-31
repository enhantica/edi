# SPDX-License-Identifier: BSD-3-Clause
"""The pattern stored in a GSAS-II project tells how its scale was fitted, whoever saved it."""

import gzip
import json
import tarfile
from pathlib import Path

import edi
import numpy as np
import pytest


def fixtures():
    for folder in (Path.cwd(), *Path(__file__).resolve().parents):
        if (folder / 'tests/fixtures/gsas_published/jobs.tar.gz').is_file():
            return folder / 'tests/fixtures'
    raise FileNotFoundError('tests/fixtures/gsas_published/jobs.tar.gz')


def load(path, capfd):
    capfd.readouterr()
    project = edi.Project.load(str(path))
    return project, capfd.readouterr().err.splitlines()  # the import's notes, a line each


def load_as(tmp_path, capfd, member, saved, revision):
    """Load a published project with only the revision that saved it changed.

    This stands in for an old project that a newer GSAS-II saved again without a fit.
    """
    if member.endswith('.gz'):
        content = gzip.decompress((fixtures() / member).read_bytes())
    else:
        with tarfile.open(fixtures() / 'gsas_published/jobs.tar.gz') as archive:
            content = archive.extractfile(member).read()
    assert content.count(saved) == 1, 'The revision stands in the file once'
    assert len(saved) == len(revision), 'The changed revision keeps the length of the file'
    path = tmp_path / 'saved.gpx'
    path.write_bytes(content.replace(saved, revision))
    return load(path, capfd)


# Sum of the calculated points less the background over the fit range, as GSAS-II stored them.
LACAMNO3 = ('SimpleMagnetic/data/LaCaMnO3.gpx', b'3438', 500826.18)
DISTORT1 = ('RigidBody/data/distort1.gpx', b'4569', 550223.63)
RECENT = ('sample_broadening/gsas/cw-isotropic-isotropic-1.gpx.gz', b'5849', 4253.0127)


@pytest.mark.parametrize(
    ('file', 'revision', 'says', 'refit'),
    [
        # Fitted before June 2021, saved by a later GSAS-II.
        (LACAMNO3, b'5849', 'older meaning of the scale', True),
        (LACAMNO3, b'5000', 'older meaning of the scale', False),  # its displacement is converted
        (LACAMNO3, b'none', 'older meaning of the scale', True),  # it does not say who saved it
        (DISTORT1, b'5849', 'older meaning of the scale', False),  # it has no displacement
        # Calculated by the present rule, under an older revision.
        (RECENT, b'3438', 'present meaning of the scale', False),
        # The revision and the pattern agree.
        (RECENT, b'5849', None, False),
    ],
)
def test_the_stored_pattern_decides_the_scale(tmp_path, capfd, file, revision, says, refit):
    member, saved, stored = file
    project, notes = load_as(tmp_path, capfd, member, saved, revision)
    project.calculate()
    data = project.experiments[0].data
    net = np.asarray(data.intensity_calc) - np.asarray(data.intensity_bkg)
    assert np.nansum(net) == pytest.approx(stored, rel=0.02), (
        'The calculated pattern agrees with the one stored in the file'
    )
    about = [note for note in notes if 'saved' in note]
    assert len(about) == (says is not None), (
        'A note appears only when revision and pattern disagree'
    )
    if says:
        assert f'but its stored pattern has the {says}' in about[0], (
            'The note says which meaning the stored pattern has'
        )
    assert ('the sample displacement may need a new fit' in ''.join(about)) == refit, (
        'A new fit of the displacement is advised only when it is needed'
    )


@pytest.mark.parametrize(
    ('saved', 'step', 'peak_sum', 'factor'),
    [
        ('5849', 0.05, 1.0, 5),
        ('3438', 0.05, 0.2, 1),
        # The pattern cannot tell: never calculated, near neither value, or a step near 0.01 deg.
        ('3438', 0.05, None, 5),
        ('5849', 0.05, None, 1),
        ('3438', 0.05, 0.5, 5),
        ('5849', 0.05, 0.5, 1),
        ('3438', 0.0102, 1.0, 1.02),
        ('5849', 0.0102, 1.0, 1),
    ],
)
def test_the_revision_decides_when_the_pattern_cannot(
    tmp_path, capfd, saved, step, peak_sum, factor
):
    base = json.loads((fixtures() / 'project_imports/metadata.gsas.json').read_text())
    link = {'phase_index': 0, 'phase_scale': [1, False], 'size_um': 1, 'microstrain_ppm': 1000}
    histogram = base['histogram'] | {
        'name': 'PWDR 1',
        'sample': {'scale': [10000, True]},
        'links': [link],
        'observations': [[10 + step * i, 4, 0.25] for i in range(400)],
    }
    if peak_sum is not None:
        histogram['peak_sum'] = peak_sum
    path = tmp_path / 'saved.gsas.json'
    content = {'format': 'gsas-ii-powder-v2', 'phases': [base['phase']]}
    source = {'filename': 'saved.gpx', 'last_saved_using': saved}
    path.write_text(json.dumps(content | {'source': source, 'histograms': [histogram]}))
    project, notes = load(path, capfd)
    scale = project.experiments[0].linked_structures[0].scale.value
    assert scale == pytest.approx(10000 * factor / (8.48 * 5.398 * 6.958 * 100), rel=1e-6), (
        'The scale follows the pattern, or the revision when it cannot tell'
    )
    overruled = (saved == '3438') != (factor != 1)
    assert sum('but its stored pattern has' in note for note in notes) == overruled, (
        'The note appears only when the pattern overrules the revision'
    )
