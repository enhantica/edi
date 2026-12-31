# SPDX-License-Identifier: BSD-3-Clause
"""A GSAS-II project saved by an older GSAS-II opens with the pattern that GSAS-II stored in it."""

import json
import math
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


# Calculated intensity less background, as the GSAS-II that saved the file stored it: the half
# heights and the top of strong peaks (2theta, value).
# LaCaMnO3 is of revision 3438, distort1 of 4569.
LACAMNO3 = (
    (22.75, 525.39), (22.95, 1772.54), (23.10, 758.84),
    (40.15, 4809.38), (40.30, 13849.80), (40.50, 4649.35),
    (46.75, 1544.40), (46.90, 3557.30), (47.05, 1752.08),
    (68.40, 1045.88), (68.55, 2501.84), (68.70, 1181.70),
    (82.45, 2573.23), (82.70, 5468.49), (82.85, 2694.53),
)  # fmt: skip
DISTORT1 = ((18.8949, 6343.09), (19.7647, 4341.89), (29.5557, 3632.00), (32.6508, 2013.66))


@pytest.mark.parametrize(
    ('member', 'stored', 'tolerance'),
    [
        # The half heights hold to 2 % only when both the scale and the displacement are right.
        ('SimpleMagnetic/data/LaCaMnO3.gpx', LACAMNO3, 0.02),
        ('RigidBody/data/distort1.gpx', DISTORT1, 0.03),
    ],
)
def test_a_pattern_of_an_older_gsas_ii(tmp_path, capfd, member, stored, tolerance):
    with tarfile.open(fixtures() / 'gsas_published/jobs.tar.gz') as archive:
        path = tmp_path / 'old.gpx'
        path.write_bytes(archive.extractfile(member).read())
    project, notes = load(path, capfd)
    project.calculate()
    data = project.experiments[0].data
    x = np.asarray(data.two_theta)
    net = np.asarray(data.intensity_calc) - np.asarray(data.intensity_bkg)
    at = [int(np.abs(x - position).argmin()) for position, _ in stored]
    np.testing.assert_allclose(net[at], [value for _, value in stored], rtol=tolerance)
    assert any('older meaning of the scale' in note for note in notes), (
        'A note says that the scale had an older meaning'
    )


def bundle(saved, *grids, radius=650.0, displacement=700.0):
    base = json.loads((fixtures() / 'project_imports/metadata.gsas.json').read_text())
    histogram, phase = base['histogram'], base['phase']
    sample = {
        'scale': [10000, True], 'radius_mm': radius,
        'displace_x': [displacement, True], 'displace_y': [0, False],
    }  # fmt: skip
    link = {'phase_index': 0, 'phase_scale': [1, False], 'size_um': 1, 'microstrain_ppm': 1000}
    source = {'filename': 'old.gpx'}
    if saved is not None:
        source['last_saved_using'] = saved
    return {
        'format': 'gsas-ii-powder-v2',
        'source': source,
        'phases': [phase],
        'histograms': [
            histogram
            | {'name': f'PWDR {i}', 'sample': sample, 'links': [link]}
            | {'observations': [[float(x), 4, 0.25] for x in grid]}
            for i, grid in enumerate(grids, 1)
        ],
    }


def load_bundle(tmp_path, content, capfd):
    path = tmp_path / 'old.gsas.json'
    path.write_text(json.dumps(content))
    return load(path, capfd)


def scale_of(experiment):
    return experiment.linked_structures[0].scale.value


VOLUME = 8.48 * 5.398 * 6.958
SCALE = 10000 / (VOLUME * 100)  # today's rule, ADR-0097
SHIFT = -0.18 / (math.pi * 650) * 700
STEP_005 = 10 + 0.05 * np.arange(400)


@pytest.mark.parametrize(
    ('saved', 'scale', 'shift'),
    [
        # GSAS-II's own notice for revision 4919: a 0.001 deg step gives a tenth of the old scale.
        ('3438', 5, 0.5),
        ('4918', 5, 0.5),
        ('4919', 1, 0.5),
        ('5776', 1, 0.5),
        ('5777', 1, 1),
        ('5849 git 1dd43114 script', 1, 1),
        ('#5849, v5.11.0 git 1dd43114', 1, 1),
    ],
)
def test_the_revision_decides_the_scale_and_the_displacement(tmp_path, capfd, saved, scale, shift):
    project, notes = load_bundle(tmp_path, bundle(saved, STEP_005), capfd)
    experiment = project.experiments[0]
    assert scale_of(experiment) == pytest.approx(SCALE * scale, rel=1e-9), (
        "The scale follows the revision's rule"
    )
    moved = experiment.instrument.calib_sample_displacement.value
    assert moved == pytest.approx(SHIFT * shift, rel=1e-9), (
        "The displacement follows the revision's rule"
    )
    older = [note for note in notes if 'older meaning' in note]
    assert len(older) == (scale != 1 or shift != 1), (
        'One note names an older meaning, and only when there is one'
    )
    assert not any('does not say' in note or 'varies' in note for note in notes), (
        'No other doubt is raised for a known revision and an even step'
    )


@pytest.mark.parametrize('saved', [None, 'unknown'])
def test_a_file_without_a_revision_is_named(tmp_path, capfd, saved):
    project, notes = load_bundle(tmp_path, bundle(saved, STEP_005), capfd)
    assert scale_of(project.experiments[0]) == pytest.approx(SCALE, rel=1e-9), (
        'A file without a revision is read by the present rule'
    )
    assert sum('does not say which GSAS-II revision' in note for note in notes) == 1, (
        'One note says that the revision is not known'
    )


def test_only_a_varying_step_is_named(tmp_path, capfd):
    gap = np.concatenate([STEP_005, STEP_005 + 30])
    project, notes = load_bundle(tmp_path, bundle('3438', gap), capfd)
    assert scale_of(project.experiments[0]) == pytest.approx(5 * SCALE, rel=1e-9), (
        'A gap between two ranges does not change the step'
    )
    assert not any('varies' in note for note in notes), 'A gap is not called a varying step'

    joined = np.concatenate([STEP_005, 30 + 0.1 * np.arange(400)])
    _, notes = load_bundle(tmp_path, bundle('3438', joined), capfd)
    assert sum('the step of PWDR 1 varies' in note for note in notes) == 1, (
        'One note names the pattern whose step varies'
    )


def test_two_tied_scales_keep_their_ratio_in_the_older_rule(tmp_path, capfd):
    content = bundle('3438', STEP_005, 10 + 0.1 * np.arange(400))
    scales = [{'name': 'Scale', 'phase': None, 'histogram': h, 'atom': None} for h in (0, 1)]
    content['relations'] = [{'terms': [[1, scales[0]], [1, scales[1]]]}]
    project, _ = load_bundle(tmp_path, content, capfd)
    first, second = (scale_of(e) for e in project.experiments)
    assert (first, second) == pytest.approx((5 * SCALE, 10 * SCALE), rel=1e-9), (
        'Each pattern takes the factor of its own step'
    )
    (relation,) = project.analysis.constraints
    aliases = {alias.parameter_unique_name: alias.id for alias in project.analysis.aliases}
    leader, follower = (
        aliases[f'{bank.name}.linked_structure.{bank.linked_structures[0].structure_id}.scale']
        for bank in project.experiments
    )
    assert relation.expression == f'{follower} = 2 * {leader}', (
        'The scale tie uses the ratio of the steps with no redundant intercept or starting value'
    )


def test_edis_own_export_names_its_revision(tmp_path, capfd):
    project, _ = load_bundle(tmp_path, bundle('5849', STEP_005), capfd)
    before = scale_of(project.experiments[0])
    project.export('GSAS-II', str(tmp_path / 'out'))
    again, notes = load(tmp_path / 'out/project.gpx', capfd)
    assert scale_of(again.experiments[0]) == pytest.approx(before, rel=1e-9), (
        "The scale survives edi's own export"
    )
    assert not any('older meaning' in note or 'does not say' in note for note in notes), (
        "edi's own export raises no doubt about its revision"
    )
