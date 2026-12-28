"Run the delivered scan endpoint with an optional post-validation I/O failure."

import ctypes
import importlib
import os
import sys
from pathlib import Path

sys.meta_path[:] = [
    finder
    for finder in sys.meta_path
    if type(finder).__module__ not in {'_crysta_editable', '_edi_editable'}
]
engine = importlib.import_module(sys.argv[1])
project = engine.Project.load(Path(sys.argv[2]))
if len(sys.argv) > 4:
    project._dry_run_into(sys.argv[4])


arm_scan_fault = None
if os.environ.get('SCAN_FAULT_READ_PATH'):
    arm_scan_fault = ctypes.CDLL(None).edi_scan_fault_arm
    arm_scan_fault.argtypes = []
    arm_scan_fault.restype = None


def iteration(_step):
    if arm_scan_fault is not None:
        arm_scan_fault()


print('scan-enter', flush=True)
if sys.argv[3] == 'direct' and sys.argv[1] == 'edi':
    getattr(project, 'fit_' + project.analysis.fitting_mode)(
        on_iteration=iteration, on_scan_start=lambda _scan: None
    )
elif sys.argv[1] == 'crysta':
    project.fit(on_iteration=iteration)
else:
    project.analysis.fit(on_iteration=iteration, on_scan_start=lambda _scan: None)
print('scan-complete', flush=True)
