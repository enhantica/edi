"""Included scan bytes are sealed before folder, archive or browser publication."""

import shutil
import struct

import pytest

from tests.system.py import test_save_policy_continuations as policy
from tests.system.py.test_request_owner_boundaries import ROUTES

tutorial_observer = policy.tutorial_observer
MUTATIONS = ('unchanged', 'same-size', 'remove', 'symlink', 'directory', 'rename', 'unreadable')
CASES = [
    (route, phase, mutation, 'plain')
    for route in ROUTES
    for phase in ('pre-core', 'copy')
    for mutation in MUTATIONS
]
CASES += [
    (route, phase, mutation, spelling)
    for route in (
        'save',
        'save-as',
        'existing-copy-folder',
        'fresh-zip',
        'web-folder',
        'web-save',
        'web-zip',
        'web-browser',
        'web-download',
    )
    for phase in ('pre-core', 'copy')
    for mutation in ('unchanged', 'same-size')
    for spelling in ('pipe', 'newline', 'unicode')
]


@pytest.mark.parametrize(('route', 'phase', 'mutation', 'spelling'), CASES)
def test_every_save_validates_linked_raw_bytes_before_any_user_publication(
    tutorial_observer, tmp_path, route, phase, mutation, spelling
):
    row = policy.observe(
        tutorial_observer, tmp_path, f'sealed-linked/{route}/{phase}/{mutation}/{spelling}'
    )
    assert row['injected'], (
        'The linked-input accident reaches a real late copy or publication frontier'
    )
    if phase == 'copy':
        assert row['boundaries'] == ['actual planned payload transfer'], (
            'The accident lands while the save copies the frame, not at its publication'
        )
    assert row['sourceConserved'], (
        'The save never changes the linked input beyond the independent external accident'
    )
    assert not row['wrongPublications'], (
        'No destination observes unplanned raw bytes, omitted frames or changed file types'
    )
    if (row['refused'] or row['replanned']) and not row['committed']:
        assert row['destinationUnchanged'], (
            'A linked-input refusal preserves every original destination byte and entry'
        )
    else:
        assert row['committed'] and row['observedPublications'] > 0, (
            'An accepted snapshot reaches its actual native, archive or browser publication'
        )
    if mutation == 'unchanged':
        assert not row['refused'] and not row['replanned'], (
            'An unchanged legal linked folder remains savable, including separator spellings'
        )


def test_folder_copy_rejects_replaced_series_with_same_size_and_mtime(tutorial_observer, tmp_path):
    fixtures = policy.ROOT / 'tests/fixtures'
    project = tmp_path / 'project'
    shutil.copytree(fixtures / 'loop_parameter_ids/line-segment', project)
    original = (fixtures / 'table_widths/series/seven-series.h5').read_bytes()
    measured = struct.pack('<4f', 500, 501, 502, 503)
    assert original.count(measured) == 1, 'The replacement changes just the authored count row'
    replacement = original.replace(measured, struct.pack('<4f', 900, 901, 902, 903))
    (tmp_path / 'linked-series.h5').write_bytes(original)
    (tmp_path / 'replacement.h5').write_bytes(replacement)

    row = policy.observe(tutorial_observer, tmp_path, 'sealed-series-copy', source=project)
    assert row['boundaries'] == ['actual planned payload transfer'], (
        'The equal-size equal-time replacement lands inside the actual series copy'
    )
    assert 'linked-series.h5' in row['error'] and 'changed' in row['error'], (
        'Folder copy reports the exact series that changed during staging'
    )
    assert not row['saved'] and not row['destinationExists'], (
        'A changed series cannot publish a folder or leave a partial destination'
    )


@pytest.mark.parametrize(
    ('route', 'phase', 'boundary'),
    [
        ('fresh-folder', 'earlier-frame', 'copy of an earlier frame'),
        (
            'fresh-folder',
            'carried-stage',
            'after writing the temporary output',
        ),
        (
            'web-folder',
            'carried-stage',
            'after writing the temporary output',
        ),
    ],
    ids=['copy-data', 'carried-desktop-save-as', 'carried-browser-save-as'],
)
def test_save_refuses_frame_rewritten_before_its_final_staging_check(
    tutorial_observer, tmp_path, route, phase, boundary
):
    row = policy.observe(
        tutorial_observer, tmp_path, f'sealed-linked/{route}/{phase}/same-size-intensity/plain'
    )
    assert row['boundaries'] == [boundary], (
        'The equal-size equal-time rewrite reaches its exact save boundary'
    )
    error = row['browserError'] if route == 'web-folder' else row['error']
    assert row['refused'] and row['frame'] in error and 'changed' in error, (
        'The save must stop and name the changed scan frame: ' + error
    )
    assert row['sourceConserved'], (
        'The save keeps the changed source and its other authored frames intact'
    )
    assert (
        not row['committed'] and not row['observedPublications'] and row['destinationUnchanged']
    ), 'A refused save must neither publish the changed frame nor leave a destination'
