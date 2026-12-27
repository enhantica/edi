# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit with a term or a phase that the pattern does not show at first (ADR-0171)."""

import json
import math
import subprocess
import sys

import edi
import numpy as np
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_groups import magnetic, pulsed

LIMIT = 30  # seconds; the fit takes less than one
LOSS = 'experiment.absorption.abscor1'
POINTS = (7500, 10000, 12000, 13000, 14000, 17000, 22000)
HIDDEN = 'experiment.background[4].intensity'
GAP = (11900, 14100)  # from before the third point to after the fifth
FIT = """
import json, sys
import edi
print('REPORT' + json.dumps(edi.Project.load(sys.argv[1]).fit_sequence()))
"""


def absorbed_project(folder):
    """Write iron with a clear absorption and a background point inside an excluded region."""
    files = pulsed.project_files('pulsed-absorbed')
    (name,) = [path for path in files if path.startswith('experiments/')]
    text = files[name] if isinstance(files[name], str) else files[name].decode()
    start = text.index('_background.type')
    end = text.index('\n\n', text.index('_background.coef'))
    level = pulsed.START['level']
    rows = '\n'.join(f'{number} {at} {level}' for number, at in enumerate(POINTS, 1))
    background = (
        '_absorption.type cylinder\n_absorption.abscor1 0.3\n\n'
        '_background.type line-segment\n\nloop_\n_background.id\n_background.position\n'
        f'_background.intensity\n{rows}'
    )
    files[name] = (text[:start] + background + text[end:]).encode()
    write_files(
        folder,
        {path: text if isinstance(text, bytes) else text.encode() for path, text in files.items()},
    )
    project = edi.Project.load(str(folder))
    bank = project.experiments[0]
    bank.excluded_regions.create(id='gap', start=GAP[0], end=GAP[1])
    # With the displacement known the pattern tells the absorption well.
    project.structure.atom_sites['Fe'].adp_iso.value = pulsed.TRUTH['adp_iso']
    points = [point.intensity for point in bank.background]
    for term in (bank.linked_structures['fe'].scale, bank.absorption.abscor1, *points):
        term.free = True
    project.save()


def test_a_run_ends_when_a_clear_effect_stands_beside_a_term_without_data(tmp_path):
    folder = tmp_path / 'project'
    absorbed_project(folder)
    try:
        run = subprocess.run(
            [sys.executable, '-c', FIT, str(folder)],
            capture_output=True,
            text=True,
            check=False,
            timeout=LIMIT,
        )
    except subprocess.TimeoutExpired:
        pytest.fail(f'Auto fit had not ended after {LIMIT} seconds')
    assert run.returncode == 0, run.stderr[-1000:]
    report = json.loads(run.stdout.partition('REPORT')[2].splitlines()[0])
    assert report['status'] == 'completed', 'The run gives a result'
    held = {row['path']: row['rule'].rpartition(':')[2] for row in report['held']}
    assert held == {HIDDEN: 'no_data'}, 'Only the background point without data is held'
    (loss,) = [row for row in report['parameters'] if row['path'] == LOSS]
    truth = pulsed.PATTERNS['pulsed-absorbed'][0]
    assert loss['value'] > 10 * loss['su'], 'The absorption is well determined'
    assert abs(loss['value'] - truth) < 5 * loss['su'], 'It is that of the pattern'


@pytest.mark.parametrize('start', ['none', 'small', 'large'])
def test_the_moments_of_a_phase_of_magnetic_peaks_alone_are_fitted(tmp_path, start):
    name = f'moment-{start}'
    folder = tmp_path / name
    write_files(folder, magnetic.project_files(name))
    project = edi.Project.load(str(folder))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run gives a result'
    moment = project.structures['nio_magnetic'].atom_site_moment['Ni']
    size = math.hypot(*(getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz'))
    assert moment.crystalaxis_y.free, 'The moment is fitted'
    assert size == pytest.approx(magnetic.MOMENT, rel=0.05), (
        'It is the moment the pattern was calculated from'
    )
    unseen = [row['path'] for row in report['held'] if row['rule'] == 'phase_not_seen']
    assert not unseen, 'At the end the pattern shows the magnetic phase, so nothing of it is held'
    # The pattern has the noise of its counts, so the best fit ends at 1 within 0.04.
    assert report['reduced_chi_square'] < 1.1, 'The end is that of the true model'


def test_the_moments_are_fitted_beside_two_nuclear_phases(tmp_path):
    folder = tmp_path / 'beside-iron'
    write_files(folder, magnetic.project_files('beside-iron'))
    project = edi.Project.load(str(folder))
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run gives a result'
    scales = project.experiments[0].linked_structures
    assert scales['iron'].scale.value > 10 * scales['iron'].scale.uncertainty, (
        'The pattern shows the second nuclear phase'
    )
    moment = project.structures['nio_magnetic'].atom_site_moment['Ni']
    size = math.hypot(*(getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz'))
    assert moment.crystalaxis_y.free, 'The moment is fitted'
    assert size == pytest.approx(magnetic.MOMENT, rel=0.05), (
        'It is the moment the pattern was calculated from'
    )
    unseen = [row['path'] for row in report['held'] if row['rule'] == 'phase_not_seen']
    assert not unseen, 'At the end the pattern shows all three phases, so nothing of them is held'
    assert report['reduced_chi_square'] < 1.1, 'The end is that of the true model'


def test_a_background_nearly_as_dense_as_the_data_is_not_fitted_unasked(tmp_path):
    # With a point for every second point of the data the background would follow the noise.
    folder = tmp_path / 'moment-large'
    write_files(folder, magnetic.project_files('moment-large'))
    project = edi.Project.load(str(folder))
    for parameter in project.free_parameters:
        parameter.free = False
    bank = project.experiments[0]
    places = list(bank.data.two_theta)[2:-2:2]
    for number, place in enumerate(places, 3):
        bank.background.create(id=str(number), position=place, intensity=300)
    points = len(places) + 2
    report = project.fit_sequence()
    held = [row for row in report['held'] if '.background[' in row['path']]
    assert len(held) == points and {row['rule'].partition(':')[2] for row in held} == {
        'dense_background'
    }, 'Each point is named, with the reason'
    assert {row['value'] for row in held} == {300}, 'The background stays as the user gave it'
    told = [text for text in report['hints'] if 'one point for ten data points' in text]
    assert len(told) == 1 and f'The background of {bank.name} is held' in told[0], (
        'The user is told once that the background is held, and why'
    )
    assert report['status'] == 'completed' and report['reduced_chi_square'] < 1.1, (
        'The other terms are fitted'
    )


def test_background_points_beyond_the_data_are_named_and_not_fitted(tmp_path):
    folder = tmp_path / 'moment-large'
    write_files(folder, magnetic.project_files('moment-large'))
    project = edi.Project.load(str(folder))
    for parameter in project.free_parameters:
        parameter.free = False
    bank = project.experiments[0]
    angles = np.array(bank.data.two_theta)
    # The last point of the project moves out of the data and still acts on them, up to the first.
    bank.background[1].position = angles[-1] + 1
    beyond = {'3': angles[0] - 3, '4': angles[-1] + 3, '5': angles[-1] + 5}
    for name, place in beyond.items():
        bank.background.create(id=name, position=place, intensity=250)
    places = {point.id: point.position for point in bank.background}
    order = sorted(places, key=places.get)
    unseen = set()
    for name in order:
        # A point matters where the line through the points changes with it.
        line = np.interp(angles, [places[key] for key in order], [key == name for key in order])
        if not line.any():
            unseen.add(name)
    assert unseen == set(beyond), 'The pattern tells the first two points and no other'
    report = project.fit_sequence()
    held = {row['path']: row for row in report['held'] if '.background[' in row['path']}
    assert set(held) == {f'experiment.background[{name}].intensity' for name in unseen}, (
        'The points without data are held, and no other'
    )
    assert {row['rule'].rpartition(':')[2] for row in held.values()} == {'no_data'}, (
        'The report says why'
    )
    for point in bank.background:
        level = point.intensity
        assert level.free == (point.id not in unseen), 'Only points with data are fitted'
        if point.id in unseen:
            assert (level.value, level.uncertainty) == (250, None), 'The others keep their value'
    (told,) = [text for text in report['hints'] if 'no data in the fitted range' in text]
    assert told.endswith(f': 3, 4 and 5 of {bank.name}.'), 'The user is told once which they are'
    moment = project.structures['nio_magnetic'].atom_site_moment['Ni']
    size = math.hypot(*(getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz'))
    assert size == pytest.approx(magnetic.MOMENT, rel=0.05), (
        'The moment is still the one the pattern was calculated from'
    )
    assert report['status'] == 'completed' and report['reduced_chi_square'] < 1.1, (
        'The end is that of the true model'
    )
