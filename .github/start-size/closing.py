# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: E501, ANN201, PLR0914
"""Start a released app, close its window as its close button does, and print how the app ended.

python closing.py alone APP OUTPUT                 twice, with nothing added to the app
python closing.py busy APP PLUGIN_FOLDER OUTPUT    with an unsent text for the assistant, then while a fit runs

"busy" presses the app's own buttons through the plugin "hand"; the assistant's program is tools/dev/assistant_peer.py.
"""

import configparser
import json
import os
import subprocess
import sys
import time
from pathlib import Path

from start import ended, settings_file, size

TREE = Path(__file__).resolve().parents[2]
PROJECT = TREE / 'docs/user/cli/pd-neut-tof_ncaf-wish-5bank_scan-6p/project'
TEXT = 'not sent yet: is the background too high?'
FEW_SECONDS = 8


def windows(pid):
    """The app's own large windows, as (handle, width, height)."""
    import ctypes  # noqa: PLC0415
    from ctypes import wintypes  # noqa: PLC0415

    user = ctypes.WinDLL('user32', use_last_error=True)
    kind = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user.EnumWindows.argtypes = [kind, wintypes.LPARAM]
    user.IsWindowVisible.argtypes = [wintypes.HWND]
    user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    found = []

    def look(window, _):
        owner, at = wintypes.DWORD(), wintypes.RECT()
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(window):
            user.GetWindowRect(window, ctypes.byref(at))
            if at.right - at.left > 600 and at.bottom - at.top > 400:
                found.append((window, at.right - at.left, at.bottom - at.top))
        return True

    user.EnumWindows(kind(look), 0)
    return found


def close(window):
    import ctypes  # noqa: PLC0415
    from ctypes import wintypes  # noqa: PLC0415

    user = ctypes.WinDLL('user32', use_last_error=True)
    user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    user.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE


def finish(process, seconds):
    """How the app ended and after how long; one that stays is stopped."""
    began = time.time()
    try:
        code = process.wait(seconds)
    except subprocess.TimeoutExpired:
        process.kill()
        return f'NOT by itself: stopped after {seconds} s ({process.wait()})', time.time() - began
    return code, time.time() - began


def run_log():
    """Whether the app's run log was left open, which makes the next start say that the last session ended unexpectedly; and its last line."""
    folders = {Path(os.environ[name]) / 'EasyDiffraction' for name in ('APPDATA', 'LOCALAPPDATA')}
    files = [file for folder in folders for file in folder.rglob('session-*')]
    marks = [file.name for file in files if file.suffix == '.running']
    logs = sorted((file for file in files if file.suffix == '.log'), key=lambda file: file.name)
    lines = logs[-1].read_text(encoding='utf-8', errors='replace').split('\n') if logs else []
    last = next((line.strip() for line in reversed(lines) if line.strip()), 'no run log')
    return f'marker left: {", ".join(marks) or "none"}; {logs[-1].name if logs else "-"} ends with: {last[:300]}'


def alone(app, output):
    env = {key: value for key, value in os.environ.items() if not key.startswith(('QT_', 'EDI_'))}
    for round_ in (1, 2):
        said = output / f'alone-{round_}.txt'
        with said.open('w') as out:
            process = subprocess.Popen([app], env=env, stdout=out, stderr=subprocess.STDOUT)
            found, until = [], time.time() + 40
            while not found and time.time() < until and process.poll() is None:
                time.sleep(0.5)
                found = windows(process.pid)
            time.sleep(5)
            if not found or process.poll() is not None:
                how = 'no window was found' if process.poll() is None else 'it ended by itself'
            else:
                window, *sides = found[0]
                close(window)
                how = f'its window, {size(sides)} with its frame, was closed'
            code, _ = finish(process, 30)
        failed = said.read_text(errors='replace').count('CreateWindowEx failed')
        print(
            f'start {round_}: the app ended with {ended(code)}; {how}; {failed} failed window creations',
            flush=True,
        )
        print(f'         {run_log()}', flush=True)


def kept_texts(kept):
    """The unsent texts in the app's settings file."""
    groups = configparser.ConfigParser(interpolation=None, strict=False)
    groups.optionxform = str
    if kept.exists():
        groups.read_string(kept.read_text(encoding='utf-8', errors='replace'))
    # Qt writes the bytes of a JSON text as "@ByteArray(...)" with every quote escaped.
    texts = []
    for name in groups.sections():
        for value in groups[name].values():
            if 'draft' not in value:
                continue
            text = value.strip().strip('"').removeprefix('@ByteArray(').removesuffix(')')
            text = text.replace('\\"', '"').replace('\\\\', '\\')
            try:
                threads = json.loads(text).get('threads', {})
            except ValueError:
                texts.append(f'unreadable: {value[:200]}')
                continue
            texts += [thread.get('draft', '') for thread in threads.values()]
    return [text for text in texts if text]


def left_running(folder):
    """What still runs out of the app's own folder."""
    ask = f"Get-CimInstance Win32_Process | Where-Object {{ $_.ExecutablePath -like '{folder}*' }} | ForEach-Object {{ $_.Name }}"
    answer = subprocess.run(
        ['powershell', '-NoProfile', '-Command', ask], capture_output=True, text=True, check=False
    )
    return answer.stdout.split()


def busy(app, plugins, output):
    kept = settings_file()
    peer = output / 'peer'
    peer.mkdir(exist_ok=True)
    starter = output / 'assistant.bat'
    starter.write_text(f'@"{sys.executable}" "{Path(__file__).with_name("peer.py")}" %*\r\n')
    wrong = 0
    for case in ('draft', 'fit'):
        kept.unlink(missing_ok=True)
        told = output / f'{case}-hand.txt'
        env = {
            **os.environ,
            'QT_PLUGIN_PATH': str(plugins),
            'QT_QPA_GENERIC_PLUGINS': 'hand',
            'EDI_HAND': case,
            'EDI_HAND_OUT': str(told),
            'EDI_HAND_TEXT': TEXT,
            'EDI_HAND_PROJECT': str(PROJECT),
            'EDI_CODEX_DEVELOPMENT_EXECUTABLE': str(starter),
            'EDI_ASSISTANT_PEER_DIR': str(peer),
        }
        said = output / f'{case}-app.txt'
        with said.open('w') as out:
            process = subprocess.Popen([app], env=env, stdout=out, stderr=subprocess.STDOUT)
            until = time.time() + 150
            while time.time() < until and process.poll() is None:
                time.sleep(0.2)
                if told.exists() and any(word in told.read_text() for word in ('ready', 'failed')):
                    break
            ready = told.exists() and 'ready' in told.read_text()
            before = kept_texts(kept)
            found = windows(process.pid) if process.poll() is None else []
            if found:
                close(found[0][0])
            code, took = finish(process, 60)
        time.sleep(1)
        left = left_running(Path(app).resolve().parent)
        good = ready and found and code == 0 and took < FEW_SECONDS and not left
        print(f'\n== closed {"with an unsent text" if case == "draft" else "while a fit runs"}')
        print(told.read_text().rstrip() if told.exists() else 'the hand was not loaded')
        print(f'the app ended with {ended(code)}, {took:.1f} s after its window was closed')
        print(run_log())
        print(f'still running afterwards: {", ".join(left) or "nothing"}')
        if case == 'draft':
            after = kept_texts(kept)
            print(f'unsent texts kept before the closing: {before}, after it: {after}')
            good = good and after == [TEXT]
        print('good' if good else 'NOT GOOD', flush=True)
        if not good:
            print(said.read_text(errors='replace')[-1500:], flush=True)
        wrong += not good
    return wrong


def main():
    app = sys.argv[2]
    output = Path(sys.argv[-1]).resolve()
    output.mkdir(parents=True, exist_ok=True)
    if sys.argv[1] == 'alone':
        alone(app, output)
        return 0
    return int(busy(app, Path(sys.argv[3]).resolve(), output) > 0)


if __name__ == '__main__':
    raise SystemExit(main())
