"""Keep parameter objects, change the project, use the objects: keep.py <case> <project folder>.

Runs in a process of its own, because an object without its row may end the process. Prints one
JSON line on what the kept objects say.
"""

import gc
import json
import sys

import edi

NEW_CELL = 3.6  # another list of reflections, so a Pawley fit writes new intensities


def first(collection):
    return next(iter(collection))


def replace(case, project, structure, experiment):
    """Do what the case names; the rows of some kept parameters leave the project."""
    if case.startswith('automatic background'):
        project.calculate()
    elif case.startswith('background cleared'):
        experiment.background = []
    elif case == 'another background type':
        experiment.background_type = 'chebyshev'
    elif case.startswith('atom removed'):
        del structure.atom_sites[first(structure.atom_sites.keys())]
    elif case == 'second Pawley fit':
        structure.cell.length_a.value = NEW_CELL
        project.analysis.fit(verbosity='off')
    else:
        raise ValueError(case)


def owner(case, project, structure, experiment):
    if case.endswith('of the experiment'):
        return experiment
    return structure if case.endswith('of the structure') else project


def refusal(parameter, name, value):
    try:
        setattr(parameter, name, value)
    except RuntimeError as error:
        return str(error)
    return 'written'


def said(parameters):
    return repr([(parameter.name, parameter.value) for parameter in parameters])


def listed_twice(case, project, structure, experiment):
    """Return the parameters to keep, and whether a second list has the same objects."""
    source = owner(case, project, structure, experiment)
    name = 'free_parameters' if case.endswith('free ones') else 'parameters'
    kept, again = list(getattr(source, name)), list(getattr(source, name))
    same = len(kept) == len(again) and all(a is b for a, b in zip(kept, again, strict=True))
    return kept, same


def run(case, folder):
    project = edi.Project.load(folder)
    structure, experiment = first(project.structures), first(project.experiments)
    if case == 'second Pawley fit':
        project.analysis.fit(verbosity='off')
    kept, same = listed_twice(case, project, structure, experiment)
    # By object, because the names cannot be asked again before the change is over.
    before = {id(parameter): said([parameter]) for parameter in kept}
    answer = {'same objects': same, 'kept': len(kept), 'points': len(experiment.background)}
    if case == 'project released':
        del project, structure, experiment
        gone = kept
    else:
        replace(case, project, structure, experiment)
        present = {id(parameter) for parameter in project.parameters}
        gone = [parameter for parameter in kept if id(parameter) not in present]
    gc.collect()
    # Other projects take the memory of whatever was freed.
    others = [edi.Project.load(folder) for _ in range(2)]
    answer['unchanged'] = all(said([one]) == before[id(one)] for one in gone)
    answer['gone'] = [parameter.name for parameter in gone]
    if case != 'project released':
        answer['attached'] = sorted({parameter.is_attached() for parameter in gone})
        answer['free'] = sorted({refusal(parameter, 'free', True) for parameter in gone})
        answer['value'] = sorted({refusal(parameter, 'value', 1.0) for parameter in gone})
        answer['still unchanged'] = all(said([one]) == before[id(one)] for one in gone)
    del others
    print(json.dumps(answer))


if __name__ == '__main__':
    run(*sys.argv[1:])
