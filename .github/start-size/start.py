# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: E501, ANN201
"""Start a released app with differently kept window sizes and print how its window and its content are sized at first.

python start.py APP PLUGIN_FOLDER OUTPUT [ROUNDS]
"""

import configparser
import json
import os
import subprocess
import sys
import time
from pathlib import Path

# The name of each case and what the run before it does to the window before it closes; None is a first start ever.
CASES = {
    'nothing kept': None,
    'a small window kept': 'small',
    'a window filling the room kept': 'fill',
    'a window as large as the screen kept': 'screen',
    'closed while maximized': 'maximize',
    'nearly filling, then maximized': 'nearly',
    'moved, at once maximized': 'soon',
    'moved, at once full screen': 'full',
}
# The state a start has to come back with, after a close in that state.
ENLARGED = {'maximize': 4, 'nearly': 4, 'soon': 4, 'full': 5}
VISIBILITY = {
    0: 'hidden',
    1: 'automatic',
    2: 'windowed',
    3: 'minimized',
    4: 'maximized',
    5: 'full screen',
}
SHOWN_MS = 2000


def settings_file():
    """Where the app keeps its preferences; only a throwaway user's may be removed."""
    if os.name == 'nt':
        base = Path(os.environ['APPDATA'])
    else:
        base = Path(os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config')
    if not os.environ.get('GITHUB_ACTIONS') and '/size/home' not in base.as_posix():
        raise SystemExit(f'not a throwaway user: {base}')
    return base / 'EasyDiffraction' / 'EasyDiffraction.ini'


def start(app, plugins, out, act, pictures=None):
    began = int(time.time() * 1000)
    env = {
        **os.environ,
        'QT_PLUGIN_PATH': str(plugins),
        'QT_QPA_GENERIC_PLUGINS': 'startsize',
        'EDI_SIZE_OUT': str(out),
        'EDI_SIZE_T0': str(began),
        'EDI_SIZE_ACT': act,
    }
    with out.with_suffix('.txt').open('w') as said:
        process = subprocess.Popen([app], env=env, stdout=said, stderr=subprocess.STDOUT)
        if pictures and sys.platform == 'darwin':
            pictures.mkdir(parents=True, exist_ok=True)
            while time.time() * 1000 - began < 7000 and process.poll() is None:
                at = int(time.time() * 1000 - began)
                subprocess.run(
                    [
                        'screencapture',
                        '-x',
                        '-t',
                        'jpg',
                        str(pictures / f'{at:05d}.jpg'),
                    ],
                    check=False,
                )
        try:
            code = process.wait(60)
        except subprocess.TimeoutExpired:
            process.kill()
            code = f'stopped after 60 s ({process.wait()})'
    lines = [json.loads(line) for line in out.read_text().splitlines()] if out.exists() else []
    if not lines:
        print(f'  the probe was not loaded; the app ended with {code}')
        print(out.with_suffix('.txt').read_text(errors='replace')[-1500:])
    return lines, code


def ended(code):
    return f'{code} ({code & 0xFFFFFFFF:#x})' if isinstance(code, int) else code


def alone(app, out):
    """Windows: start the app without the probe, close its window as its close button does, and print how it ended."""
    import ctypes  # noqa: PLC0415
    from ctypes import wintypes  # noqa: PLC0415

    user = ctypes.WinDLL('user32', use_last_error=True)
    kind = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user.EnumWindows.argtypes = [kind, wintypes.LPARAM]
    user.IsWindowVisible.argtypes = [wintypes.HWND]
    user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    env = {key: value for key, value in os.environ.items() if not key.startswith(('QT_', 'EDI_'))}
    with out.open('w') as said:
        process = subprocess.Popen([app], env=env, stdout=said, stderr=subprocess.STDOUT)
        found, until = [], time.time() + 40

        def look(window, _):
            owner, at = wintypes.DWORD(), wintypes.RECT()
            user.GetWindowThreadProcessId(window, ctypes.byref(owner))
            if owner.value == process.pid and user.IsWindowVisible(window):
                user.GetWindowRect(window, ctypes.byref(at))
                if at.right - at.left > 600 and at.bottom - at.top > 400:
                    found.append((window, at.right - at.left, at.bottom - at.top))
            return True

        while not found and time.time() < until and process.poll() is None:
            time.sleep(0.5)
            user.EnumWindows(kind(look), 0)
        time.sleep(5)
        if not found or process.poll() is not None:
            how = 'no window was found' if process.poll() is None else 'it ended by itself'
        else:
            window, *sides = found[0]
            user.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE
            how = f'its window, {size(sides)} with its frame, was closed'
        try:
            code = process.wait(30)
        except subprocess.TimeoutExpired:
            process.kill()
            code = f'stopped after 30 s ({process.wait()})'
    failed = out.read_text(errors='replace').count('CreateWindowEx failed')
    print(f'{how}; the app ended with {ended(code)}, {failed} failed window creations', flush=True)


def size(values):
    return 'x'.join(f'{value:g}' for value in values[-2:]) if values else '-'


def compact(line):
    parts = [f'{line["t"]:>6.0f} ms  {line["what"]:<17}']
    if 'ms' in line:
        parts.append(f'{line["ms"]:.0f} ms')
    if 'frame' in line:
        parts.append(f'#{line["frame"]}')
    if 'available' in line:
        parts.append(f'{line["screen"]} available {line["available"]} ratio {line["ratio"]:g}')
    if 'window' in line:
        x, y, *_ = line['window']
        parts.append(
            f'window {size(line["window"])} at {x:g},{y:g}  root {size(line["root"])}  content {size(line.get("content"))}'
            f'  bar {line.get("app bar", ["-"])[0]}  padding {line["padding"]}  safe {line["safe area"]}'
            f'  {VISIBILITY[line["visibility"]]}'
        )
    if 'drawn pixels' in line:
        parts.append(f'drawn {size(line["drawn pixels"])} px')
    if line.get('native'):
        parts.append(
            'native ' + ' '.join(f'{key}={value}' for key, value in line['native'].items())
        )
    return '  '.join(parts)


def kept_sizes(kept):
    """The two groups that keep the window: edi's own and the base components'."""
    groups = configparser.ConfigParser(interpolation=None)
    groups.optionxform = str
    if kept.exists():
        groups.read_string(kept.read_text(encoding='utf-8', errors='replace'))
    names = [
        name for name in groups.sections() if name in {'Window', 'ApplicationWindow.Geometry'}
    ]
    return '  '.join(f'[{name}] {dict(groups[name])}' for name in names) or 'nothing'


def apart(lines):
    """For how long, after the first picture, the picture on the screen is not as large as the window; and by how much."""
    ratio = next((line['ratio'] for line in lines if line['what'] == 'screen'), 1)
    window = drawn = began = None
    pixels, total, most = {}, 0, (0, 0)
    for line in lines:
        native = line.get('native', {})
        if 'client' in native:
            window = tuple(native['client'])
        elif 'view' in native:
            window = tuple(round(side * ratio) for side in native['view'][2:])
        elif 'window' in line:
            window = tuple(round(side * ratio) for side in line['window'][2:])
        if line['what'] == 'frame':
            pixels[line['frame']] = tuple(line.get('drawn pixels', window))
        elif line['what'] == 'frame on screen':
            drawn = pixels.get(line['frame'], drawn)
        if drawn is None or window is None:
            continue
        if drawn == window:
            if began is not None:
                total, began = total + line['t'] - began, None
        elif line['what'] != 'closing':
            began = line['t'] if began is None else began
            most = max(
                most,
                tuple(a - b for a, b in zip(window, drawn, strict=True)),
                key=lambda gap: sum(map(abs, gap)),
            )
        else:
            break
    if began is not None:
        total += lines[-1]['t'] - began
    return total, most


def measured(lines):
    """The lines before the probe changes the window."""
    until = next((line['t'] for line in lines if line['what'] == 'the probe acts'), float('inf'))
    return [line for line in lines if line['t'] < until]


def stood(lines, act):
    """The last size the window had while it was neither maximized nor full screen, for longer than the system's own steps."""
    sizes = [line for line in lines if 'window' in line]
    if act in {
        'soon',
        'full',
    }:  # the size asked for: macOS holds the full screen size for a while before the state
        # Windows makes the window a few pixels larger than Qt was asked for.
        asked = [
            line['window']
            for line in sizes
            if line['visibility'] == 2
            and 0 <= line['window'][2] - 1000 <= 10
            and 0 <= line['window'][3] - 700 <= 10
        ]
        return asked[-1] if asked else None
    good = [
        line
        for line, after in zip(sizes, sizes[1:], strict=False)
        if line['visibility'] == 2 and after['t'] - line['t'] >= 100
    ]
    return good[-1]['window'] if good else None


def fits(window, lines):
    """Whether the first screen's free area has room for a window of this size."""
    room = next(line['available'] for line in lines if line['what'] == 'screen')
    return window[2] <= room[2] and window[3] <= room[3]


def ordinary(before, lines):
    """An ordinary window comes back as it was closed, or not larger if the screen has no room for it."""
    old, now = (
        next((line['window'] for line in reversed(run) if line['what'] == 'closing'), None)
        for run in (before, lines)
    )
    if old is None or now is None:
        return 'NOT GOOD: a size is missing'
    same = old == now if fits(old, before) else old[2] >= now[2] and old[3] >= now[3]
    return 'good' if same else f'NOT GOOD: closed as {old}, came back as {now}'


def verdict(act, before, lines, gave_up):
    """What is wrong with a start after a close with an enlarged window; the system's own word counts, not only Qt's."""
    if act not in ENLARGED:
        return ordinary(before, lines) if act else ''
    seen = [line for line in measured(lines) if 'window' in line]
    pictures = [line for line in seen if line['what'] == 'frame']
    if not pictures:
        return 'NOT GOOD: no picture'
    wrong = []
    state = VISIBILITY[ENLARGED[act]]
    for when, line in (('first', pictures[0]), ('last', pictures[-1])):
        if line['visibility'] != ENLARGED[act]:
            wrong.append(f'{when} {VISIBILITY[line["visibility"]]}, not {state}')
    natives = [line['native'] for line in seen if 'zoomed' in line.get('native', {})]
    if ENLARGED[act] == 4 and natives and not natives[-1]['zoomed']:
        wrong.append('the system says it is not maximized')
    if size(pictures[0]['window']) != size(pictures[0].get('content')):
        wrong.append('content not as large as the window')
    if gave_up:
        old = stood(before, act)
        now = next(
            (line['window'] for line in reversed(lines) if line['what'] == 'closing'),
            None,
        )
        if old is None and act not in {
            'soon',
            'full',
        }:  # enlarged by the system before the case began
            return (
                'NOT GOOD: ' + '; '.join(wrong)
                if wrong
                else 'good; no size to go back to is known'
            )
        if old is not None and not fits(old, before):  # the app makes it as large as the free area
            room = next(line['available'] for line in before if line['what'] == 'screen')
            old = [*old[:2], min(old[2], room[2]), min(old[3], room[3])]
        if old is None or now is None or old[2:] != now[2:]:
            wrong.append(f'goes back to {size(now)}, not {size(old)}')
        elif old != now and fits(old, before):
            wrong.append(f'goes back to the place {now[:2]}, not {old[:2]}')
    return 'NOT GOOD: ' + '; '.join(wrong) if wrong else 'good'


def summary(name, lines):
    """The first picture on the screen against the settled one, and the size after the state was given up."""
    after = next((line for line in reversed(lines) if line['what'] == 'closing'), None)
    lines = measured(lines)
    frames = [line for line in lines if line['what'] == 'frame']
    on_screen = {line['frame']: line['t'] for line in lines if line['what'] == 'frame on screen'}
    seen = [line for line in frames if line['frame'] in on_screen]
    if not seen:
        return f'{name:<38} no frame was shown'
    first, last = seen[0], seen[-1]

    def sizes(line):
        return (
            line['window'][2:],
            line.get('content', [0, 0, 0, 0])[2:],
            line.get('drawn pixels'),
        )

    total, most = apart(lines)
    settled = next(line for line in seen if sizes(line) == sizes(last))
    began = on_screen[first['frame']]
    held = max(
        (line['ms'] for line in lines if line['what'] == 'event loop held' and line['t'] > began),
        default=0,
    )
    return (
        f'{name:<38} {size(first["window"]):>10} {size(first.get("content")):>10} {size(first.get("drawn pixels")):>10} '
        f'{size(last["window"]):>10} {size(last.get("content")):>10} {size(last.get("drawn pixels")):>10} '
        f'{began:>7.0f} {on_screen[settled["frame"]] - began:>8.0f} {held:>6.0f}  {total:>6.0f} {f"{most[0]},{most[1]}":>9}  {VISIBILITY[last["visibility"]]:<11} {size(after["window"]) if after else "-"}'
    )


def main():
    app, plugins, output = (
        sys.argv[1],
        Path(sys.argv[2]).resolve(),
        Path(sys.argv[3]).resolve(),
    )
    rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 2
    output.mkdir(parents=True, exist_ok=True)
    kept, table, unread, before = settings_file(), [], 0, []
    if os.name == 'nt':
        for round_ in (1, 2):
            print(f'== without the probe, start {round_}: ', end='')
            alone(app, output / f'alone-{round_}.txt')
    for number, (name, act) in enumerate(CASES.items(), 1):
        for round_ in range(1, rounds + 1):
            if act is None or round_ == 1:
                kept.unlink(missing_ok=True)
            if act and round_ == 1:
                before, _ = start(app, plugins, output / f'{number}-before.jsonl', act)
                left = [line for line in before if 'window' in line]
                print(f'\n== {name}: left as\n{compact(left[-1]) if left else "nothing"}')
                print(f'  kept: {kept_sizes(kept)}')
            pictures = output / f'{number}-pictures' if round_ == 1 else None
            # The last start gives up its state after the measurement: the size the window goes back to.
            act_after = 'normal' if round_ == rounds else ''
            lines, code = start(
                app, plugins, output / f'{number}-{round_}.jsonl', act_after, pictures
            )
            print(f'\n== {name}, start {round_}, ended with {ended(code)}', flush=True)
            shown = next((line['t'] for line in lines if line['what'] == 'show event'), 0)
            for line in lines:
                if line['t'] <= shown + SHOWN_MS or line['what'] == 'closing':
                    print(compact(line))
            table.append(
                f'{summary(f"{name} {round_}", lines)}  {verdict(act, before, lines, round_ == rounds)}'.rstrip()
            )
            before = (
                before if act in ENLARGED else lines
            )  # an ordinary window is held against the start before
            unread += not any(line['what'] == 'frame' for line in lines)
    print(
        '\nsizes at the first picture and at the last; times in ms, "settled" from the first picture,\n'
        '"apart" while the picture was not as large as the window'
    )
    print(
        f'{"":<38} {"window":>10} {"content":>10} {"drawn px":>10} {"window":>10} {"content":>10} {"drawn px":>10} '
        f'{"first":>7} {"settled":>8} {"held":>6} {"apart":>6} {"by px":>9}  state       closed as  enlarged again'
    )
    print('\n'.join(table))
    return int(unread > 0)


if __name__ == '__main__':
    raise SystemExit(main())
