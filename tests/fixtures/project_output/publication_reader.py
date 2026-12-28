"""Open or save a project when the parent process releases the reader."""

import ctypes
import json
import os
import sys
from pathlib import Path

import edi


def main():
    operation, project_path, destination = sys.argv[1:]
    ready = int(os.environ['EDI_COMMAND_PUBLICATION_CONTENDER_FD'])
    set_contender_enabled = ctypes.CDLL(None).edi_command_publication_set_contender_enabled
    set_contender_enabled.argtypes = [ctypes.c_int]
    set_contender_enabled.restype = None
    set_contender_enabled(0)
    project = edi.Project.load(project_path) if operation in {'save', 'report'} else None
    os.write(ready, b'r')
    sys.stdin.readline()
    set_contender_enabled(1)
    try:
        if project is None:
            path = Path(project_path)
            project = edi.Project.load(
                path / 'project.edi' if operation == 'reopen-file' else path
            )
        if operation == 'save':
            project.metadata.name = 'Saved while calc was running'
            project.save()
        elif operation == 'save-as':
            project.save_as(Path(destination))
        elif operation == 'report':
            project.report.save_cif(Path(destination))
        else:
            series = {
                experiment.name: list(experiment.data.intensity_calc)
                for experiment in project.experiments
            }
            print(json.dumps(series))
    finally:
        os.write(ready, b'd')


if __name__ == '__main__':
    main()
