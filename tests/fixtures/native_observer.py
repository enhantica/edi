"""Arm the loaded native I/O observer around an actor's measured operation."""

import ctypes
import os


def set_native_observer(*, active: bool) -> None:
    setter = ctypes.CDLL(None).edi_native_observer_set_active
    setter.argtypes = [ctypes.c_int]
    setter.restype = None
    setter(int(active))
    os.environ['EDI_C08_NATIVE_OBSERVER_ACTIVE'] = '1' if active else '0'
