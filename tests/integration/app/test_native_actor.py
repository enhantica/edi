"""A row that is late, or ends its host, fails alone; the rows after it still run."""

import sys

import pytest

from tests.integration.app import native_actor
from tools.ci.known_reds import timed_out

HOST = """#!{python}
import sys, time
from pathlib import Path
arguments = sys.argv[1:]
at = arguments.index('-o')
rows = arguments[2:at]
log = Path(arguments[at + 1].removesuffix(',txt'))
permit = Path(str(log) + '.permit')
failed = 0
with log.open('w') as out:
    for row in rows:
        print('NATIVE_OWNER_READY ' + row, file=out, flush=True)
        while permit.read_text() != row:
            time.sleep(0.002)
        if 'late' in row:
            time.sleep(60)
        if 'long' in row:
            time.sleep(0.9)
        if 'ends' in row:
            sys.exit(3)
        suite, _, function = row.partition('::')
        result = 'FAIL!' if 'wrong' in row else 'PASS '
        failed += 'wrong' in row
        print(f'{{result}} : host::{{suite}}::{{function}}()', file=out)
        print('NATIVE_OWNER_DONE ' + row, file=out, flush=True)
    print(f'Totals: {{len(rows) - failed + 2}} passed, {{failed}} failed, 0 skipped', file=out)
sys.exit(int(failed > 0))
"""


@pytest.mark.skipif(sys.platform == 'win32', reason='The host is a script with a #! line')
def test_a_late_row_and_a_dead_host_fail_alone(tmp_path, monkeypatch):
    runner = tmp_path / 'host'
    runner.write_text(HOST.format(python=sys.executable))
    runner.chmod(0o755)
    monkeypatch.setenv('EDI_APP_TEST_RUNNER', str(runner))
    monkeypatch.setattr(native_actor, 'require_pointer_driver', lambda _runner: None)
    names = ['one', 'late', 'two', 'ends', 'wrong', 'three', 'ends_too', 'long']
    rows = ['Rows::test_' + name for name in names]
    actor = native_actor.NativeActor(tmp_path, 'rows.qml', rows, timeout=0.6, limits={rows[-1]: 5})
    passed, late = [], []
    try:
        for row in rows:
            try:
                actor.run(row)
            except AssertionError as error:
                if timed_out(type(error).__name__):
                    late.append(row.removeprefix('Rows::test_'))
                continue
            passed.append(row.removeprefix('Rows::test_'))
    finally:
        actor.close()
    assert passed == ['one', 'two', 'three', 'long'], (
        'Only the late, the wrong and the ended rows fail'
    )
    assert late == ['late'], 'Only the late row fails by its time limit, which is no known red'
