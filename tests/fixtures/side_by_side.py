"""Run independent programs side by side; their results come in the order given."""

import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

WORKERS = min(4, os.cpu_count() or 1)


def run_all(commands: list, environments: list, timeout: float) -> list:
    """Each program's CompletedProcess, or TimeoutExpired with what it wrote in its place.

    When the wait ends early, at the limit of the test's set-up, the programs end with it.
    """
    running, stopped = set(), []

    def one(command, environment):
        if stopped:
            return None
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
            return subprocess.CompletedProcess(command, process.returncode, stdout, stderr)

    with ThreadPoolExecutor(WORKERS) as pool:
        try:
            return list(pool.map(one, commands, environments))
        except BaseException:
            stopped.append(True)
            for process in list(running):
                process.kill()
            raise
