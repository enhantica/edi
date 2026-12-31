"""Every copied-tree save validates exact content before its user publication."""

import pytest

from tests.system.py import test_save_policy_continuations as policy

tutorial_observer = policy.tutorial_observer

# Derived from the public Session entry points and their physical branches:
# save (opened archive and all browser places), saveAs, saveProjectAs,
# saveWebProjectAs, downloadWebProject, completeAssistantSaveAs. A
# new unsaved model has no prior opaque tree. Ordinary Save retains opaque
# user files through its native writer and belongs to the same sealed boundary.
ROUTES = tuple(route for route in policy.ROUTES if route != 'unsaved-folder') + (
    'save-archive',
    'web-save-zip',
    'web-save-browser',
    'web-browser',
    'web-copy-browser',
    'assistant-folder',
    'assistant-zip',
    'assistant-copy-folder',
    'assistant-copy-zip',
)
MUTATIONS = (
    'unchanged',
    'same-size',
    'remove',
    'add',
    'hidden',
    'symlink',
    'directory',
    'rename',
    'unreadable',
)
CASES = [
    (route, phase, mutation, 'plain')
    for route in ROUTES
    for phase in ('pre-core', 'copy')
    for mutation in MUTATIONS
] + [
    (route, phase, 'same-size', spelling)
    for route in ROUTES
    for phase in ('pre-core', 'copy')
    for spelling in ('pipe', 'newline', 'unicode')
]


@pytest.mark.parametrize(('route', 'phase', 'mutation', 'spelling'), CASES)
def test_user_publication_contains_only_the_complete_planned_payload(
    tutorial_observer, tmp_path, route, phase, mutation, spelling
):
    row = policy.observe(
        tutorial_observer, tmp_path, f'sealed-publication/{route}/{phase}/{mutation}/{spelling}'
    )
    assert row['injected'], (
        'The late accident must reach a real copy, core-write or user publication boundary'
    )
    assert not row['wrongPublications'], (
        'No unplanned content, missing entry or changed entry type becomes user-visible, '
        'even when a later content check refuses or rolls back'
    )
    assert row['sourceConserved'], (
        'Saving never changes the authored source beyond the injected external accident'
    )
    if (row['refused'] or row['replanned']) and not row['committed']:
        assert row['destinationUnchanged'], (
            'A refused or replanned save leaves every prior destination byte and entry unchanged'
        )
    else:
        assert row['committed'] and row['observedPublications'] > 0, (
            'An accepted save reaches an observed actual user publication boundary'
        )


@pytest.mark.parametrize('route', ROUTES)
def test_unchanged_input_still_reaches_its_real_publication(tutorial_observer, tmp_path, route):
    row = policy.observe(
        tutorial_observer, tmp_path, f'sealed-publication/{route}/pre-core/unchanged/plain'
    )
    assert not row['refused'] and not row['replanned'], (
        'Content validation must continue to admit an unchanged planned payload'
    )
    assert row['committed'] and row['observedPublications'] > 0 and not row['wrongPublications'], (
        'Each unchanged-input control actually publishes its complete authored payload'
    )


# A zip member's name must be one every system can store, so a zip save refuses a pipe or a line
# break in a file's name. A folder keeps both.
@pytest.mark.parametrize('route', [route for route in ROUTES if 'zip' in route] + ['save-archive'])
@pytest.mark.parametrize(
    ('spelling', 'shown'),
    [('pipe', 'payload|part'), ('newline', r'payload\x0Apart')],
    ids=['pipe', 'newline'],
)
def test_a_zip_save_names_the_file_it_cannot_store(
    tutorial_observer, tmp_path, route, spelling, shown
):
    row = policy.observe(
        tutorial_observer, tmp_path, f'sealed-publication/{route}/pre-core/unchanged/{spelling}'
    )
    assert row['refused'] and not row['committed'], (
        'A zip save refuses a project with a file whose name a zip cannot hold'
    )
    said = row['error'] + row['browserDetails']
    assert 'user-inputs/' + shown in said, 'The message names the refused file'
    assert row['destinationUnchanged'] and row['sourceConserved'], (
        'The refused save leaves the earlier archive and the project as they were'
    )
