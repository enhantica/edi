"""Print the memory blocks that removing one of two experiments asks for, and what is left."""

import ctypes
import json
import sys
import warnings

import edi

counter = ctypes.CDLL(None).allocated_blocks
counter.restype = ctypes.c_ulong
project = edi.Project.load(sys.argv[1])
parameters = len(project.parameters)
warnings.simplefilter('ignore')
start = counter()
project.experiments.remove('twin')
blocks = counter() - start
print(
    json.dumps({
        'parameters': parameters,
        'blocks': blocks,
        'aliases': len(project.analysis.aliases),
        'constraints': len(project.analysis.constraints),
    })
)
