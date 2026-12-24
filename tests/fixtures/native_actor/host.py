"""A stand-in for the Qt host: it speaks the rows' protocol, and a row's tag says how the row goes.

`good` passes, `bad` fails its own assertion, `late` never ends, `gone` ends the host, `mute` is
never announced, and `needs-setting` passes only with the environment of the first host.
"""

import os
import sys
import time
from pathlib import Path


def main(arguments):
    log = Path(arguments[arguments.index('-o') + 1].removesuffix(',txt'))
    permit = Path(str(log) + '.permit')
    failures = 0
    rows = arguments[2 : arguments.index('-o')]
    with log.open('w', encoding='utf-8') as stream:

        def say(line):
            stream.write(line + '\n')
            stream.flush()

        for row in rows:
            name, _, tag = row.partition(':test_row:')
            kind = tag.split('_')[0]
            if kind == 'mute':
                time.sleep(60)
            say('QDEBUG : NATIVE_OWNER_READY ' + row)
            while permit.read_text(encoding='utf-8') != row:
                time.sleep(0.002)
            if kind == 'late':
                time.sleep(60)
            if kind == 'gone':
                return 3
            failed = kind == 'bad' or (
                kind == 'needs-setting' and 'NATIVE_ACTOR_SETTING' not in os.environ
            )
            failures += failed
            say('QDEBUG : NATIVE_OWNER_DONE ' + row)
            result = 'FAIL!  ' if failed else 'PASS   '
            say(f'{result}: edi_app::{name.rstrip(":")}::test_row({tag})')
        say(f'Totals: {len(rows) - failures + 2} passed, {failures} failed, 0 skipped')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
