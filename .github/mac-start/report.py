# SPDX-License-Identifier: BSD-3-Clause
"""What a Mac job may print: threads and functions by public names only (the filter of the earlier crash jobs)."""

import json
import re
import subprocess
from pathlib import Path

OUT = Path('build/mac-start').resolve()
OUT.mkdir(parents=True, exist_ok=True)

UNKNOWN = '(engine or unknown)'
PROGRAMS = {'edi_app', 'edi_app_tests', 'EasyDiffraction'}
NEVER = re.compile(r'crysta|sleef|0x[0-9a-f]{3,}|/Users/|/private/|/var/|/tmp/|/opt/|/Volumes/', re.I)
# Every word of this repository's own sources: these are public.
PUBLIC = {word for folder in ('app/src', 'core/src', 'core/include') for path in Path(folder).rglob('*')
          if path.suffix in ('.cpp', '.hpp', '.mm', '.h')
          for word in re.findall(r'[A-Za-z_]\w*', path.read_text(encoding='utf-8', errors='replace'))}
results = (OUT / 'results.txt').open('a', buffering=1)


def guarded(text):
    """The last check of every line that leaves this script."""
    return '\n'.join('(line withheld)' if NEVER.search(line) else line for line in text.splitlines())


def say(text):
    text = guarded(text)
    print(text, flush=True)
    results.write(text + '\n')


def keep(name, text):
    (OUT / name).write_text(guarded(text) + '\n', encoding='utf-8')


def ask(*command, limit=60):
    """What a system tool prints, or nothing when it fails."""
    try:
        return subprocess.run(command, capture_output=True, text=True, errors='replace', timeout=limit).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ''


def image_name(name, path):
    """An image by its file name, and whether every function in it may be named: Qt, the system and the C++ library."""
    name = Path(name or path or '?').name
    system = path.startswith(('/usr/lib/', '/System/'))
    known = system or re.fullmatch(r'Qt[A-Z]\w*|libQt6\w+(\.\d+)*\.dylib|libc\+\+(abi)?(\.\d+)*\.dylib|libq(cocoa|offscreen)\.dylib', name)
    if name in PROGRAMS:
        return name, False
    return (name, True) if known and not NEVER.search(name) else ('another image', False)


def function_name(symbol, image, known):
    """A function by name only where that name is known to be public."""
    symbol = symbol.strip()
    if symbol.startswith(('_Z', '__Z')):
        symbol = ask('c++filt', symbol).strip() or symbol
    if not symbol or symbol.startswith(('0x', '???')) or NEVER.search(symbol):
        return UNKNOWN
    if known:
        return symbol[:200]
    if image not in PROGRAMS:
        return UNKNOWN
    if symbol in ('main', 'start'):
        return symbol
    # The program holds the engine too. Its own functions: in edi's namespaces, by words the sources have, no arguments.
    name = symbol.replace('(anonymous namespace)', 'anonymous').split('(')[0]
    while '<' in name:
        shorter = re.sub(r'<[^<>]*>', '', name)
        if shorter == name:
            return UNKNOWN
        name = shorter
    if re.fullmatch(r'(edi|edi_app)(::~?[A-Za-z_]\w*)+', name) and set(re.findall(r'[A-Za-z_]\w*', name)) <= PUBLIC | {'anonymous'}:
        return name
    return UNKNOWN


def thread_name(name):
    known = re.fullmatch(r'com\.apple\.[\w.-]+|Thread \(pooled\)|QSG\w+|QQml\w+|QThread|QDBus\w+', name or '')
    return name if known and not NEVER.search(name) else 'unnamed or other'


def report_text(text):
    """A crash report as threads and frames."""
    body = json.loads(text.split('\n', 1)[1])
    # The program the test linked itself: its functions are named by the same rule as the app's.
    own = Path(body.get('procPath') or '?').name
    images = [('edi_app', False) if Path(i.get('path') or '').name == own else image_name(i.get('name'), i.get('path') or '')
              for i in body.get('usedImages', [])]
    wrong = body.get('faultingThread', -1)

    def frame(place, at):
        number = at.get('imageIndex', -1)
        image, known = images[number] if 0 <= number < len(images) else ('no image', False)
        where = f' +{at.get("imageOffset", 0)}' if known and image.startswith('lib') else ''
        return f'  {place:>3} {image:<30} {function_name(at.get("symbol") or "", image, known)}{where}'

    told = body.get('exception') or {}
    kind = [v for v in (told.get('type'), told.get('signal')) if re.fullmatch(r'[A-Z_]+', v or '')]
    address = re.search(r' at 0x([0-9a-f]+)', told.get('subtype') or '')
    if address:
        kind.append('address near zero' if int(address[1], 16) < 65536 else 'address elsewhere')
    lines = ['crash: ' + ', '.join(kind)]
    shown = list(lines)
    for number, thread in enumerate(body.get('threads', [])):
        title = f'thread {number}, {thread_name(thread.get("name") or thread.get("queue"))}{", CRASHED" if number == wrong else ""}'
        block = [title, *(frame(place, at) for place, at in enumerate(thread.get('frames', [])))]
        lines += block
        if number in (0, wrong):
            shown += block[:50]
    return '\n'.join(lines), '\n'.join(shown)


PYTHON = {name.lower() for name in dir(__import__('builtins'))} | set(
    'e in no not such file or directory module named is was of the to a an and with for from failed error errors passed '
    'warning warnings during collection setup call teardown interrupted ran tests exit code status timeout signal pytest '
    'python permission denied found missing none true false returned non zero import cannot'.split())


def reason_line(line):
    """A Python failure's reason: a word is shown only when Python's own, a number, or used in edi's public sources."""
    words = re.sub(r'(?:/|\\b[A-Za-z]:)[^\s\'"]*|0x[0-9a-fA-F]+', '(path)', line)
    return re.sub(r'[A-Za-z_][A-Za-z_0-9]*', lambda w: w[0] if w[0] == 'path' or w[0].lower() in PYTHON or w[0] in PUBLIC else '(word)', words)


def output_text(text):
    """Of a program's output only the kinds of line that are known."""
    lines = []
    for line in text.splitlines():
        if re.match(r'(docs-capture: |edi: graphics|(PASS|SKIP|XFAIL) +: |Totals: |[=\d. ]*\d+ (passed|failed)|[.FEsx]+ +\[ *\d+%\])', line):
            lines.append(line)
        elif found := re.match(r'(FAIL!? +: [\w:]+(\([\w ./:-]*\))?)', line):
            lines.append(found[1])
        elif 'The Qt host' in line:
            lines += ['the test: ' + re.search(r'The Qt host [\w ]+', line)[0]]
            lines += [f'  the app: {step}' for step in re.findall(r"app: ((?:click|choose) [\w. =-]+)", line)]
        elif found := re.search(r"(?:QINFO|QDEBUG|QWARN) .*? (app: (?:click|choose|page|project)[\w. :=-]*)", line):
            lines.append(found[1])
        elif re.match(r'E  +\S|[=\d. ]*\d+ errors? in |ERROR |ImportError|\S*[Pp]ython\S*: |[A-Z]\w+Error: ', line):
            lines.append(reason_line(line)[:200])
        elif found := re.search(r'(Segmentation fault|Abort trap|Bus error)', line):
            lines.append(found[1])
    return '\n'.join(lines)


def sample_text(text):
    """What `sample` saw of a waiting program: each thread's main path, by the same names as a crash report."""
    paths = {}
    for found in re.finditer(r'^ *0x[0-9a-f]+ - +0x[0-9a-f]+ +\+?(\S+) .*?(/\S.*)$', text, re.M):
        paths[Path(found[2]).name] = found[2]
    lines, last, inside = [], -1, False
    for line in text.splitlines():
        if line.startswith('Call graph:'):
            inside = True
            continue
        if inside and line.startswith(('Total number', 'Sort by top')):
            break
        if not inside:
            continue
        if found := re.match(r'^ +(\d+) (Thread_\w+)(?:: (.*))?', line):
            name = re.sub(r'^DispatchQueue_\w+: |  \(serial\)$|  \(concurrent\)$', '', found[3] or '').strip()
            lines.append(f'{found[1]} samples, thread {thread_name(name)}')
            last = -1
            continue
        found = re.match(r'^([ +!:|]*)(\d+) (.*?)  \(in ([^)]+)\)', line)
        # The first child of each function is its most frequent one: the others are left out.
        if not found or len(found[1]) <= last:
            continue
        last = len(found[1])
        image, known = image_name(found[4], paths.get(found[4], ''))
        lines.append(f'  {found[2]:>5} {image:<30} {function_name(found[3], image, known)}')
    return '\n'.join(lines)
