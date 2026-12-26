"""Run independent programs side by side; their results come in the order given."""

import os
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

WORKERS = min(4, os.cpu_count() or 1)


@contextmanager
def started(commands: list, environments: list, timeout: float, ended=None):
    """The programs' futures, in the order given; those still running at the end end with it.

    A future holds a CompletedProcess, or TimeoutExpired with what the program wrote.
    `ended` is called with each program's place in the list and its seconds as soon as it ends.
    """
    running, stopped = set(), []

    def one(number, command, environment):
        if stopped:
            return None
        start = time.monotonic()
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
            except subprocess.TimeoutExpired as error:
                process.kill()
                error.output, error.stderr = process.communicate()
                return error
            finally:
                running.discard(process)
                if ended and not stopped:
                    ended(number, time.monotonic() - start)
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
