# SPDX-License-Identifier: BSD-3-Clause
"""Run the real sync CLI with a controlled file-operation fault or pause."""

import errno
import os
import runpy
import sys
from pathlib import Path

FIRST = Path('app/resources/fonts/Icons/ed-solid.ttf').resolve()
LATE = Path('website/icons.json').resolve()


def announce(event):
    print(event, flush=True)


def pause_after_first_replace():
    replace = os.replace

    def paused(source, destination, *args, **kwargs):
        result = replace(source, destination, *args, **kwargs)
        if Path(destination).resolve() == FIRST:
            announce('first copy published')
            sys.stdin.readline()
        return result

    os.replace = paused


def observe_blocking_lock():
    """Signal only if a real nonblocking acquire proves the other writer holds the lock."""
    if os.name == 'nt':
        import msvcrt  # noqa: PLC0415 - Windows only

        lock = msvcrt.locking
        blocking, probe = msvcrt.LK_LOCK, msvcrt.LK_NBLCK
    else:
        import fcntl  # noqa: PLC0415 - Unix only

        lock = fcntl.flock
        blocking, probe = fcntl.LOCK_EX, fcntl.LOCK_EX | fcntl.LOCK_NB

    def observed(fd, mode, *args):
        if mode == blocking:
            try:
                return lock(fd, probe, *args)
            except OSError as error:
                if error.errno not in {errno.EACCES, errno.EAGAIN, errno.EDEADLK}:
                    raise
                announce('second writer waiting on a held lock')
        return lock(fd, mode, *args)

    if os.name == 'nt':
        msvcrt.locking = observed
    else:
        fcntl.flock = observed


def reject_backup_read():
    read = Path.read_bytes

    def denied(path):
        if path.resolve() == FIRST:
            announce('injected backup read refusal')
            raise OSError('injected backup read refusal')
        return read(path)

    Path.read_bytes = denied


def reject_publish_and_restore():
    replace = os.replace
    open_file = Path.open
    recovering = False

    def denied(source, destination, *args, **kwargs):
        nonlocal recovering
        target = Path(destination).resolve()
        if target == LATE and not recovering:
            recovering = True
            announce('injected late publish refusal')
            raise OSError('injected late publish refusal')
        if target == FIRST and recovering:
            announce('injected restore refusal')
            raise OSError('injected restore refusal')
        return replace(source, destination, *args, **kwargs)

    def opened(path, mode='r', *args, **kwargs):
        if recovering and path.resolve() == FIRST and any(flag in mode for flag in 'wax+'):
            announce('injected restore refusal')
            raise OSError('injected restore refusal')
        return open_file(path, mode, *args, **kwargs)

    os.replace = denied
    Path.open = opened


if __name__ == '__main__':
    probe, revision = sys.argv[1:]
    {
        'pause': pause_after_first_replace,
        'observe-lock': observe_blocking_lock,
        'backup-read': reject_backup_read,
        'restore': reject_publish_and_restore,
    }[probe]()
    sys.argv = ['tools/motif/sync.py', revision]
    runpy.run_path(sys.argv[0], run_name='__main__')
