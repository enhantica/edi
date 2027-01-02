#!/usr/bin/env python3
"""The web app calls no function that only a source left out of it defines (ADR-0023 §6).

The web app is built without the assistant, voice input and the demo. A call to one of their
functions compiles there, since the header declares it, and only the linker, at the end of the long
web build, finds that nothing defines it. So each source the web build compiles is read here as its
compiler sees it, without the parts that `#if EDI_APP_ASSISTANT` and the like take out, and may not

- call a free or static function that the header of a left-out source declares and does not define;
- make an object of a class such a header declares, when the class has functions of that kind.

It reads text, so a member function called on an object that came from elsewhere, or a call made
by a macro, is left to the linker.
"""

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIST = 'app/CMakeLists.txt'
# What the web build defines, and what it does not. A name in neither keeps both sides of its #if.
VALUES = {
    'EDI_APP_ASSISTANT': False,
    'EDI_APP_VOICE': False,
    'EDI_UI_INSTRUMENTATION': False,
    '__EMSCRIPTEN__': True,
}
DEFINED = {'__EMSCRIPTEN__': True, 'Q_OS_WASM': True, 'EDI_APP_ASSISTANT': True} | dict.fromkeys(
    ('_WIN32', '_MSC_VER', '__APPLE__', 'Q_OS_WIN', 'Q_OS_MACOS', 'EDI_HAS_NATIVE_MATH'), False
)
DIRECTIVE = re.compile(r'\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)')
TERM = re.compile(r'\s*(!?)\s*(?:defined\s*\(?\s*(\w+)\s*\)?|(\w+))\s*$')
COMMENT_OR_TEXT = re.compile(
    r'//[^\n]*|/\*.*?\*/|R"(\w*)\(.*?\)\1"|"(?:[^"\\\n]|\\.)*"|(?<!\w)\'(?:[^\'\\\n]|\\.)*\'',
    re.DOTALL,
)


def condition(text: str, defined: dict, values: dict) -> bool | None:
    """Whether an #if holds where these names are defined; None when that is not known."""
    text = re.sub(r'\bdefined\s*\(\s*(\w+)\s*\)', r'defined \1', text)
    # From the inner brackets out, each gives way to its answer; that of a macro is not known.
    while inner := re.search(r'(\w*)\s*\(([^()]*)\)', text):
        answer = None if inner[1] else condition(inner[2], defined, values)
        text = f'{text[: inner.start()]} known_{answer} {text[inner.end() :]}'
    values = {**values, 'known_True': True, 'known_False': False}
    some = [_all(part, defined, values) for part in text.split('||')]
    return True if True in some else None if None in some else False


def _all(text: str, defined: dict, values: dict) -> bool | None:
    each = []
    for part in text.split('&&'):
        term = TERM.match(part)
        value = None
        if term:
            value = defined.get(term[2]) if term[2] else values.get(term[3])
        each.append(value if value is None or not (term and term[1]) else not value)
    return False if False in each else None if None in each else True


def web_text(text: str, defined: dict = DEFINED, values: dict = VALUES) -> str:
    """The source as the web build reads it: comments, texts and left-out lines are blank.

    Other names than the web's read it as another build does (one_platform.py).
    """
    text = COMMENT_OR_TEXT.sub(
        lambda m: ('' if m[0][0] == '/' else '""') + '\n' * m[0].count('\n'), text
    )
    lines, open_ifs = [], []
    for line in text.split('\n'):
        found = DIRECTIVE.match(line)
        if found:
            kind, rest = found[1], found[2].strip()
            if kind in {'if', 'ifdef', 'ifndef'}:
                now = condition(rest, defined, values) if kind == 'if' else defined.get(rest)
                if kind == 'ifndef' and now is not None:
                    now = not now
                open_ifs.append([
                    now,
                    now,
                ])  # this branch, and whether one before or this was taken
            elif kind == 'endif':
                open_ifs.pop()
            else:
                taken = open_ifs[-1][1]
                now = True if kind == 'else' else condition(rest, defined, values)
                open_ifs[-1][0] = False if taken else None if taken is None and now else now
                open_ifs[-1][1] = True if taken or now else None if None in {taken, now} else False
        hidden = found or any(now is False for now, _ in open_ifs)
        lines.append('' if hidden else line)
    return '\n'.join(lines)


def web_sources(cmake: str) -> set[str]:
    """The .cpp files of the app's module that no option adds, and main.cpp."""
    block = re.search(
        r'qt_add_qml_module\(edi_app_module\b((?:[^()#]|#[^\n]*|\([^()]*\))*)\)', cmake
    )
    listed = re.sub(r'#[^\n]*', '', block[1]) if block else ''
    return {f'app/{name}' for name in re.findall(r'\bsrc/\w+\.cpp\b', listed)} | {'app/main.cpp'}


# A declaration without a body: what it returns, its name and its arguments.
DECLARED = re.compile(
    r'(?:^|(?<=[;{}:]))\s*(?:\[\[\w+\]\]\s*)?((?:[\w:&*<>,\s]|\[\[\w+\]\])*?[\w>&*])[\s&*]+(\w+)\s*'
    r'\((?:[^(){};]|\([^()]*\)|\{\})*\)\s*(?:const\b|noexcept\b|override\b|\s)*;'
)
CLASS = re.compile(r'\b(?:class|struct)\s+(\w+)\s*(?:final\s*)?(?::[^;{}()]*)?\{')


def body(text: str, start: int) -> int:
    """Where the brace opened at `start` closes."""
    depth = 0
    for at in range(start, len(text)):
        depth += {'{': 1, '}': -1}.get(text[at], 0)
        if depth == 0:
            return at
    return len(text)


def declared(header: str) -> tuple[set[str], dict[str, set[str]]]:
    """The free functions a header declares without a body, and each class's functions."""
    classes, rest, at = {}, '', 0
    while found := CLASS.search(header, at):
        end = body(header, found.end() - 1)
        inner = header[found.end() : end]
        classes[found[1]] = {
            m[2]
            for m in DECLARED.finditer(inner)
            if not re.search(r'\b(?:return|friend|using)\b', m[1])
        }
        rest += header[at : found.start()]
        at = end + 1
    rest += header[at:]
    free = {
        m[2]
        for m in DECLARED.finditer(rest)
        if not re.search(r'\b(?:return|friend|using|typedef|inline|constexpr)\b', m[1])
    }
    return free, {name: functions for name, functions in classes.items() if functions}


def problems(files: dict[str, str], web: set[str]) -> list[str]:
    """Each call from a source in `web` into one of `files` that is left out."""
    left_out = {Path(name).stem for name in files if name.endswith('.cpp') and name not in web}
    left_out -= {Path(name).stem for name in web}
    text = {n: web_text(t) for n, t in files.items() if n in web or n.endswith('.hpp')}
    headers = {Path(name).name: name for name in text if name.endswith('.hpp')}
    includes = {}
    # web_text blanks the included names, so a header taken out by an #if is found by its line.
    for name, kept in text.items():
        shown = kept.split('\n')
        includes[name] = {
            Path(m[1]).name
            for i, line in enumerate(files[name].split('\n'))
            if (m := re.match(r'\s*#\s*include\s*[<"]([^">]+)[">]', line)) and shown[i].strip()
        } & set(headers)
    offers = {h: declared(text[n]) for h, n in headers.items() if Path(h).stem in left_out}
    found = []
    for name in sorted(web & set(text)):
        seen, todo = set(), set(includes[name])
        while todo:
            header = todo.pop()
            seen.add(header)
            todo |= includes[headers[header]] - seen
        # What a kept header does in its own body counts for the source that includes it.
        for header in sorted(seen & set(offers)):
            free, classes = offers[header]
            for user in [name, *sorted(headers[h] for h in seen if Path(h).stem not in left_out)]:
                found += [
                    f'{user}:{line}: {what} is defined only in a source the web app leaves out '
                    f'({Path(header).stem}.cpp): put the use under #if EDI_APP_ASSISTANT'
                    for line, what in uses(text[user], free, classes)
                ]
    return list(dict.fromkeys(found))


def uses(text: str, free: set[str], classes: dict[str, set[str]]) -> list[tuple[int, str]]:
    """The line and name of each call to a function of `free`, and of each object of `classes`."""
    found = []
    for function in filter(text.__contains__, free):
        if re.search(
            rf'::{function}\s*\([^;{{}}]*\)[^;{{}}]*\{{', text
        ):  # a member of the same name
            own = True
        else:
            own = bool(
                re.search(rf'\b[\w>&*]+[\s&*]+{function}\s*\([^;{{}}]*\)\s*(?:\w+\s*)*\{{', text)
            )
        calls = rf'(?<![\w.>~:]){"edi_app::" if own else "(?:edi_app::|::)?"}{function}\s*\('
        found += [(m.start(), f'{function}()') for m in re.finditer(calls, text)]
    for name, functions in classes.items():
        if name not in text:
            continue
        made = (
            rf'(?:\bnew\s+|\bmake_(?:unique|shared)<\s*)(?:edi_app::)?{name}\b'
            rf'|(?<![\w:]){name}\s+\w+\s*[;({{=]'
        )
        found += [(m.start(), name) for m in re.finditer(made, text)]
        called = rf'(?<!\w){name}::({"|".join(sorted(functions))})\s*\('
        found += [(m.start(), f'{name}::{m[1]}()') for m in re.finditer(called, text)]
    return sorted((text.count('\n', 0, at) + 1, what) for at, what in set(found))


def tree() -> dict[str, str]:
    names = subprocess.run(
        ['git', 'ls-files', 'app/main.cpp', 'app/src', 'assistant/native'],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    ).stdout.split()
    return {
        n: (ROOT / n).read_text(encoding='utf-8') for n in names if n.endswith(('.cpp', '.hpp'))
    }


HEADER = """namespace edi_app {
/// Lets a field break a long run.
void wrap(Item* field);

/// A panel: its rows; its count.
class Panel : public Item {
 public:
    Panel();
    /// How many there are.
    static int count();
};
struct Plain { bool on = true; };
}
"""
START = '#include "panel.hpp"\n'
REFUSED = {
    'a call': 'void f(Item* e) { edi_app::wrap(e); }\n',
    'a call without its namespace': 'void f(Item* e) { wrap(e); }\n',
    'a static function': 'int f() { return Panel::count(); }\n',
    'an object': 'void f() { auto* p = new Panel(); }\n',
    'a call in the other branch': '#if !EDI_APP_ASSISTANT\nvoid f() { wrap(0); }\n#endif\n',
    'a call on the web alone': '#ifdef __EMSCRIPTEN__\nvoid f() { wrap(0); }\n#endif\n',
}
ALLOWED = {
    'a call the switch takes out': '#if EDI_APP_ASSISTANT\nvoid f() { wrap(0); }\n#endif\n',
    'a call for the desktop': '#if EDI_APP_ASSISTANT && !defined(__EMSCRIPTEN__)\n'
    'void f() { wrap(0); }\n#endif\n',
    'the else of a web part': '#ifdef __EMSCRIPTEN__\n#else\nvoid f() { wrap(0); }\n#endif\n',
    'a part of the UI trace': '#if EDI_UI_INSTRUMENTATION\nvoid f() { wrap(0); }\n#endif\n',
    'the same name elsewhere': 'void f() { edi::wrap(0); Other::wrap(0); }\n',
    'a member of that name': 'void f(Other& o) { o.wrap(0); }\n',
    'a function of its own': 'void Other::wrap(int) {}\nvoid Other::f() { wrap(0); }\n',
    'a comment and a text': '// wrap(0)\nconst char* t = "wrap(0)";\n',
    'plain data': 'void f() { Plain p; }\n',
}


def self_test() -> int:
    def planted(text: str) -> list[str]:
        files = {
            'app/src/panel.hpp': HEADER,
            'app/src/panel.cpp': '',
            'app/src/used.cpp': START + text,
        }
        return problems(files, {'app/src/used.cpp'})

    wrong = [kind for kind, text in REFUSED.items() if len(planted(text)) != 1]
    wrong += [kind for kind, text in ALLOWED.items() if planted(text)]
    if wrong:
        print(f'web_calls self-test: wrong about {wrong}', file=sys.stderr)
        return 1
    print('web_calls self-test: every planted call is refused, and nothing else')
    return 0


def main() -> int:
    if '--self-test' in sys.argv[1:]:
        return self_test()
    files = tree()
    web = web_sources((ROOT / LIST).read_text(encoding='utf-8'))
    if len(web) < 50 or not web <= set(files):
        print(f"web_calls: cannot read the web app's sources from {LIST}", file=sys.stderr)
        return 1
    found = problems(files, web)
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
