"""Run independent programs side by side; their results come in the order given."""

import os
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

WORKERS = min(4, os.cpu_count() or 1)


def outcome(code: int) -> str:
    """How a program ended, by its exit code; a negative one is the signal that ended it."""
    if code == 0:
        return 'passed'
    return f'failed with code {code}' if code > 0 else f'ended by signal {-code}'


@contextmanager
def started(commands: list, environments: list, timeout: float, ended=None):
    """The programs' futures, in the order given; those still running at the end end with it.

    A future holds a CompletedProcess, or TimeoutExpired with what the program wrote.
    As soon as a program ends, `ended` is called with its place in the list, its seconds and how
    it ended.
    """
    running, stopped = set(), []

    def one(number, command, environment):
        if stopped:
            return None
        start = time.monotonic()
        how = 'stopped with the set-up'
        with subprocess.Popen(
            command,
            env=environment,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            encoding='utf-8',
            errors='backslashreplace',
        ) as process:
            running.add(process)
            try:
                stdout, stderr = process.communicate(timeout=timeout)
                how = outcome(process.returncode)
            except subprocess.TimeoutExpired as error:
                process.kill()
                how = f'stopped by its limit of {timeout:.0f} s'
                error.output, error.stderr = process.communicate()
                return error
            finally:
                running.discard(process)
                if ended and not stopped:
                    ended(number, time.monotonic() - start, how)
            return subprocess.CompletedProcess(command, process.returncode, stdout, stderr)

    pool = ThreadPoolExecutor(WORKERS)
    try:
        yield [
            pool.submit(one, number, command, environment)
            for number, (command, environment) in enumerate(
                zip(commands, environments, strict=True)
            )
        ]
    finally:
        stopped.append(True)
        for process in list(running):
            process.kill()
        pool.shutdown()


def run_all(commands: list, environments: list, timeout: float, ended=None) -> list:
    """Each program's CompletedProcess, or TimeoutExpired with what it wrote in its place.

    When the wait ends early, at the limit of the test's set-up, the programs end with it.
    """
    with started(commands, environments, timeout, ended) as programs:
        return [program.result() for program in programs]
