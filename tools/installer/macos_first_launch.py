# SPDX-License-Identifier: BSD-3-Clause
"""Try the first launch of the quarantined app and keep whole-screen evidence when available."""

import subprocess
import sys
import time
from pathlib import Path
from typing import TextIO

COMMAND_TIMEOUT = 60
LAUNCH_WAIT = 10


def command_status(command: list[str], output: TextIO) -> str:
    """Run one GUI command with a bound and return its outcome for the evidence."""
    try:
        result = subprocess.run(
            command, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
            timeout=COMMAND_TIMEOUT, check=False,
        )  # fmt: skip
    except subprocess.TimeoutExpired:
        return f'timed out after {COMMAND_TIMEOUT} seconds'
    return 'ok' if result.returncode == 0 else f'exit {result.returncode}'


def capture_first_launch(app: str, executable: str, evidence: Path) -> None:
    """Record the launch, capture availability, and whether the app process was seen."""
    screenshot = evidence / 'first-launch.png'
    with (evidence / 'gui-commands.log').open('w', encoding='utf-8') as log:
        launch = command_status(['open', '-n', app], log)
        time.sleep(LAUNCH_WAIT)
        capture = command_status(['screencapture', '-x', str(screenshot)], log)
    if capture != 'ok' or not screenshot.is_file() or screenshot.stat().st_size == 0:
        screenshot.unlink(missing_ok=True)
        detail = 'no image was written' if capture == 'ok' else capture
        capture = f'screen capture not permitted or unavailable ({detail})'
    try:
        processes = subprocess.check_output(['ps', '-axo', 'command='], text=True, timeout=5)
        running = any(
            line == executable or line.startswith(executable + ' ')
            for line in processes.splitlines()
        )
        observed = 'yes' if running else 'no'
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
        observed = 'unknown'
    result = f'Open: {launch}\nApp process running: {observed}\nWhole-screen capture: {capture}\n'
    (evidence / 'first-launch.txt').write_text(result, encoding='utf-8')
    print(result, end='')


if __name__ == '__main__':
    capture_first_launch(sys.argv[1], sys.argv[2], Path(sys.argv[3]))
