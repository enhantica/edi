# SPDX-License-Identifier: BSD-3-Clause
"""The assistant shows a value it sets in a table row whatever the length of the row's name."""

import re
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    tool_call,
)

LONG = 'Si_tetrahedral_site_number_1_of_the_lower_layer'


@pytest.mark.parametrize('width', [360, 1280])
@pytest.mark.parametrize('name', ['Si1', 'O1_apical1', LONG], ids=['short', 'ten', 'long'])
def test_a_value_in_a_table_row_is_set_in_view(main_actor, tmp_path, name, width):  # noqa: F811 - the pytest fixture
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    for file in project.rglob('*.edi'):
        text = re.sub(r'(?m)^A(?=\s)', name, file.read_text(encoding='utf-8'))
        file.write_text(text.replace('atom_site.A.', f'atom_site.{name}.'), encoding='utf-8')
    actor = main_actor([[]], show_actions=True)
    if width != 1280:
        actor.command('resize', width=width)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    path = next(
        row['path']
        for row in actor.last['ui']['project']['parameters']
        if row['path'].endswith('.occupancy') and name in row['path']
    )
    actor.configure_turns([
        [tool_call('set_parameters', 'one', values=[{'path': path, 'value': 0.77}])]
    ])
    actor.connect()
    actor.request('Set the occupancy to 0.77.')
    actor.until(
        lambda row: bool(actor.responses()) and row['ui']['state'] == 'idle',
        visible_progress=True,
        seconds=20,
    )
    assert actor.responses()[0]['result']['success'], 'The value must be set'
    log = (actor.folder / 'host.stderr').read_text(encoding='utf-8')
    assert 'could not be shown' not in log, (
        'The field is in view, so the assistant must set it there and not after a wait, unseen'
    )
