"""Save on the desktop while another program writes into the project folder."""

import pytest

from tests.system.py import test_save_policy_continuations as policy

tutorial_observer = policy.tutorial_observer
PROJECT = policy.ROOT / 'tests/fixtures/projects/pd-neut-tof_si-sepd/project'


def save(tutorial_observer, tmp_path, kind):
    row = policy.observe(tutorial_observer, tmp_path, f'save-arrival/{kind}', source=PROJECT)
    assert row['arrived'], (
        'The other program must write after staging and before the folder is replaced: '
        + row['message']
    )
    assert row['nothingLeftBeside'], 'A save leaves no folder of its own beside the project'
    return row


@pytest.mark.parametrize(
    'kind',
    [
        'add',
        'add-hidden',
        'add-nested',
        'add-new-folder',
        'add-dot-underscore-alone',
        'add-with-system-file',
        'change',
        'change-same-size',
        'change-hidden',
        'change-nested',
    ],
)
def test_save_stops_and_names_a_file_another_program_wrote(tutorial_observer, tmp_path, kind):
    row = save(tutorial_observer, tmp_path, kind)
    assert row['fileKept'], 'The file the other program wrote during the save is still there'
    assert not row['saved'], 'A save that would lose a file of another program does not succeed'
    assert row['folderAsItWas'], 'After a stopped save the project folder is as it was'
    assert row['file'] in row['message'], 'The message names the file, so the user can find it'
    assert row['secondSaved'] and row['secondDescribed'], (
        'The next save goes through and writes the project: ' + row['secondMessage']
    )
    assert row['secondFileKept'], 'The next save keeps the file the other program wrote'


def test_save_stops_and_names_a_project_file_edited_elsewhere(tutorial_observer, tmp_path):
    row = save(tutorial_observer, tmp_path, 'change-structure')
    assert row['fileKept'], "The user's edit of the structure's file is still there"
    assert not row['saved'], (
        'A save that would lose an edit made in another program does not succeed'
    )
    assert row['folderAsItWas'], 'After a stopped save the project folder is as it was'
    assert row['file'] in row['message'], 'The message names the file, so the user can find it'
    assert not row['secondSaved'] and row['file'] in row['secondQuestion'], (
        'The next save asks the user before it replaces the edit'
    )
    assert row['secondFileKept'], 'The edit stays until the user has answered'


@pytest.mark.parametrize(
    'kind',
    [
        'none',
        'system-finder-new',
        'system-finder-changed',
        'system-thumbnails',
        'system-thumbnails-nested',
        'system-folder-settings',
        'system-attributes-of-a-file',
        'sync-time',
    ],
)
def test_save_goes_through_beside_the_files_the_system_makes(tutorial_observer, tmp_path, kind):
    row = save(tutorial_observer, tmp_path, kind)
    assert row['saved'], (
        'A file only the system reads, or a new time alone, does not stop a save: '
        + row['message']
    )
    assert row['described'], 'The save writes the change the user made'
    assert row['notesKept'], "The save keeps the user's own files beside the project's"
    assert row['secondSaved'] and row['secondDescribed'], (
        'The next save goes through as well: ' + row['secondMessage']
    )
