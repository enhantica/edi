"""Print the memory blocks that one removal, or one edit of a value, asks for, and what is left."""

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
scale = project.experiments['bank'].linked_structures['phase'].scale
scale.value = 0.25  # what only a first edit does is not counted
start = counter()
if sys.argv[2] == 'removal':
    project.experiments.remove('twin')
else:
    scale.value = 0.75
blocks = counter() - start
print(
    json.dumps({
        'parameters': parameters,
        'blocks': blocks,
        'aliases': len(project.analysis.aliases),
        'constraints': len(project.analysis.constraints),
    })
)
