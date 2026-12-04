# SPDX-License-Identifier: BSD-3-Clause
"""Force two real icon sync invocations to overlap in one checkout."""

import json
import subprocess
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

from tests.integration.py.test_motif_sync import (
    BEGIN,
    COPIES,
    END,
    PIN,
    REPORT_BLOB,
    changed_build,
    digest,
    icon_trees,  # noqa: F401 - shared isolated Motif build fixture
    pixi_task,
    probe_command,
    run,
    snapshot,
)


def assert_complete_build(product, expected):
    pin = json.loads((product / PIN).read_text(encoding='utf-8'))
    assert pin == expected, 'The pin must name a complete revision and its upstream digests'
    copies = {}
    for source, relative in COPIES.items():
        data = (product / relative).read_bytes()
        if source == REPORT_BLOB:
            data = BEGIN + data.split(BEGIN, 1)[1].split(END, 1)[0] + END
        copies[source] = digest(data)
    assert copies == expected['files'], 'Every output must match the one pinned revision'


@contextmanager
def sync_actor(product, env, probe, revision):
    with subprocess.Popen(
        probe_command(probe, revision),
        cwd=product,
        env=env,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    ) as process:
        try:
            yield process
        finally:
            if process.poll() is None:
                process.kill()


def await_signal(process, signal):
    def read():
        return any(line.rstrip() == signal for line in process.stdout)

    with ThreadPoolExecutor(max_workers=1) as reader:
        result = reader.submit(read)
        try:
            return result.result(timeout=8)
        except TimeoutError:
            process.kill()
            raise


def test_overlapping_motif_syncs_leave_one_complete_revision(icon_trees):  # noqa: F811
    product, motif, env = icon_trees
    first_build = changed_build(motif)
    second_build = changed_build(motif)
    second_env = env | {'XDG_CACHE_HOME': str(motif.with_name('second-cache'))}
    before = snapshot(product)

    with sync_actor(product, env, 'pause', first_build['commit']) as first:
        assert await_signal(first, 'first copy published'), (
            'The first real sync must pause after replacing its first asset'
        )
        with sync_actor(product, second_env, 'observe-lock', second_build['commit']) as second:
            waiting = await_signal(second, 'second writer waiting on a held lock')
            if not waiting:
                second.wait(timeout=8)
            first.communicate(input='resume\n', timeout=8)
            second.communicate(timeout=8)

    assert first.returncode == 0, 'The first writer must finish its publication'
    expected = second_build if waiting else first_build
    assert_complete_build(product, expected)
    assert (second.returncode == 0) == waiting, (
        'The overlapping writer must wait for the lock or refuse while it is held'
    )
    assert snapshot(product).keys() == before.keys(), (
        'Serializing writers must leave no extra staged files in the checkout'
    )
    if not waiting:
        retry = run(product, second_env, [*pixi_task('motif-sync'), second_build['commit']])
        assert retry.returncode == 0, 'The refused revision must be valid once the lock is free'
        assert_complete_build(product, second_build)
