# SPDX-License-Identifier: BSD-3-Clause
"""Inject ordinary X11 pointer and keyboard events on the isolated witness display."""

import ctypes
import re
import sys
from pathlib import Path

display_file = Path(sys.argv[1])
if not (display_file.parent / 'port').is_file() or not (display_file.parent / 'profile').is_dir():
    raise SystemExit("use the headed witness launcher's display file")
display_name = display_file.read_text(encoding='ascii').strip()
if not re.fullmatch(r':[0-9]+', display_name):
    raise SystemExit('invalid isolated X11 display')

x11 = ctypes.CDLL('libX11.so.6')
xtst = ctypes.CDLL('libXtst.so.6')
ptr = ctypes.c_void_p
x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
x11.XOpenDisplay.restype = ptr
x11.XCloseDisplay.argtypes = [ptr]
x11.XSync.argtypes = [ptr, ctypes.c_int]
x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
x11.XStringToKeysym.restype = ctypes.c_ulong
x11.XKeysymToKeycode.argtypes = [ptr, ctypes.c_ulong]
x11.XKeysymToKeycode.restype = ctypes.c_ubyte
x11.XkbKeycodeToKeysym.argtypes = [ptr, ctypes.c_ubyte, ctypes.c_int, ctypes.c_int]
x11.XkbKeycodeToKeysym.restype = ctypes.c_ulong
xtst.XTestFakeMotionEvent.argtypes = [
    ptr,
    ctypes.c_int,
    ctypes.c_int,
    ctypes.c_int,
    ctypes.c_ulong,
]
xtst.XTestFakeButtonEvent.argtypes = [ptr, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
xtst.XTestFakeKeyEvent.argtypes = [ptr, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
display = x11.XOpenDisplay(display_name.encode('ascii'))
if not display:
    raise SystemExit(f'cannot open {display_name}')


def _keycode(name: str) -> tuple[int, int]:
    sym = x11.XStringToKeysym(name.encode('ascii'))
    code = x11.XKeysymToKeycode(display, sym)
    if not code:
        raise SystemExit(f'key unavailable: {name}')
    return sym, code


def _key_event(code: int, down: int) -> None:
    if not xtst.XTestFakeKeyEvent(display, code, down, 0):
        raise SystemExit('XTest refused keyboard event')


command, *args = sys.argv[2:]
try:
    if command == 'click' and len(args) == 2:
        x, y = map(int, args)
        if not xtst.XTestFakeMotionEvent(display, -1, x, y, 0):
            raise SystemExit('XTest refused pointer movement')
        for down in (1, 0):
            if not xtst.XTestFakeButtonEvent(display, 1, down, 0):
                raise SystemExit('XTest refused click')
    elif command == 'key' and args:
        codes = [_keycode(name)[1] for name in args]
        for code in codes:
            _key_event(code, 1)
        for code in reversed(codes):
            _key_event(code, 0)
    elif command == 'type' and len(args) == 1:
        aliases = {' ': 'space', '/': 'slash', '.': 'period', '-': 'minus', '_': 'underscore'}
        shift = _keycode('Shift_L')[1]
        for ch in args[0]:
            sym, code = _keycode(aliases.get(ch, ch))
            needs_shift = x11.XkbKeycodeToKeysym(display, code, 0, 0) != sym
            if needs_shift:
                if x11.XkbKeycodeToKeysym(display, code, 0, 1) != sym:
                    raise SystemExit(f'key unavailable in the active layout: {ch}')
                _key_event(shift, 1)
            _key_event(code, 1)
            _key_event(code, 0)
            if needs_shift:
                _key_event(shift, 0)
    else:
        raise SystemExit('use click X Y, key KeySym [KeySym...], or type TEXT')
finally:
    x11.XSync(display, 0)
    x11.XCloseDisplay(display)
