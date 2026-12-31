# SPDX-License-Identifier: BSD-3-Clause
"""Opening a project names the comments a save does not keep, and only those (ADR-0137)."""

import shutil
import time

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

PROJECT = fixture_project('pd-neut-cwl_lbco-hrpt')
FILE = 'experiments/hrpt.edi'
HEADING = '#\\#CIF_2.0\n'
NAME = '_instrument.name HRPT\n'
NAMED = '_instrument.name {}\n'


@pytest.fixture
def project(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(PROJECT, folder)
    return folder


def _said(folder, text, capfd):
    """What opening says a save does not keep of the experiment file, holding `text`."""
    (folder / FILE).write_bytes(text.encode())
    capfd.readouterr()
    edi.Project.load(folder)
    said = [line for line in capfd.readouterr().err.splitlines() if 'a save does not keep' in line]
    prefix, suffix = f'Warning: {FILE} holds ', ', which a save does not keep'
    assert all(line.startswith(prefix) and line.endswith(suffix) for line in said), said
    return [line[len(prefix) : -len(suffix)] for line in said]


@pytest.mark.parametrize(
    ('change', 'said'),
    [
        (lambda text: text, []),
        (lambda text: HEADING + text, []),
        (lambda text: '\ufeff' + HEADING + text, []),
        (lambda text: (HEADING + text).replace('\n', '\r\n'), []),
        (lambda text: HEADING + '# measured at night\n' + text, ['a comment']),
        (lambda text: '\ufeff' + HEADING + '# measured at night\n' + text, ['a comment']),
        (lambda text: (HEADING + '# 1\n' + text + '# 2\n').replace('\n', '\r\n'), ['2 comments']),
        (lambda text: (HEADING + '# 1\n# 2\n' + text).replace('\n', '\r'), ['2 comments']),
        (lambda text: HEADING.rstrip() + ' measured at night\n' + text, ['a comment']),
        (lambda text: text + '# the last line, without an end', ['a comment']),
        (lambda text: text.replace('\nloop_\n', '\nloop_ # rows # below\n', 1), ['a comment']),
        (lambda text: text.replace(NAME, NAMED.format("'HRPT #2'")), []),
        (lambda text: text.replace(NAME, NAMED.format("'HRPT #2' # old")), ['a comment']),
        (lambda text: text.replace(NAME, NAMED.format('\n;HRPT\n# 2\n;')), []),
    ],
    ids=[
        'none',
        'heading',
        'byte-order-mark',
        'heading-windows-lines',
        'below-the-heading',
        'below-mark-and-heading',
        'windows-lines',
        'old-mac-lines',
        'on-the-heading',
        'last-line',
        'behind-a-word',
        'in-quotes',
        'behind-quotes',
        'in-a-text-block',
    ],
)
def test_the_comments_of_a_file(project, capfd, request, change, said):
    text = (project / FILE).read_text()
    changed = change(text)
    assert (changed == text) == (request.node.callspec.id == 'none')
    assert _said(project, changed, capfd) == said


def test_the_heading_before_each_dataset(tmp_path, capfd):
    """26.20 wrote the heading before every dataset of a file."""
    folder = tmp_path / 'project'
    shutil.copytree(PROJECT.parents[1] / 'pd-neut-tof_ho2bacuo5-wish/project', folder)
    file = folder / 'experiments/wish.edi'
    text = file.read_text()
    assert text.count('\ndata_') >= 1
    file.write_text(HEADING + text.replace('\ndata_', '\n' + HEADING + 'data_'))
    edi.Project.load(folder)
    assert 'a save does not keep' not in capfd.readouterr().err


@pytest.mark.parametrize('comment', ['first line', 'last line'])
def test_a_long_file_is_read_once(project, capfd, comment):
    """Four times the rows take 6 to 8 times the work, not the 26 of a search from every number.

    Both times are of this process, so the limit between them holds on a slow machine too.
    """
    head = (project / FILE).read_text().split('_data.intensity_meas_su\n')[0]

    def work(count):
        table = ''.join(f'{10 + 100 * i / count:.6f} 100 10\n' for i in range(count))
        text = head + '_data.intensity_meas_su\n' + table
        text = '# a comment\n' + text if comment == 'first line' else text + '# a comment\n'
        times = []
        for _ in range(3):
            start = time.process_time()
            assert _said(project, text, capfd) == ['a comment']
            times.append(time.process_time() - start)
        return min(times)

    few, many = work(25000), work(100000)
    assert many < 14 * few, f'{few:.2f} s for the rows, {many:.2f} s for four times as many'
