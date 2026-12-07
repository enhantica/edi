"""CoSiO from the completed external calculation, with an isolated rotation variant."""

from pathlib import Path

from tests.fixtures.magnetic_pnma import reference

ROOT = Path(__file__).parent
CHILD = (ROOT / 'cosio-isodistort-child.cif').read_text()
STRUCTURE = 'isodistort-output'
ROTATIONS = (-0.014, 0.030, 0.040, -0.014, 0.030, 0.040, -0.014, 0.030, 0.040, -0.014)


def project(path, case, experiment=None):
    if case == 'magnetic-only':
        source = (ROOT.parent / 'magnetic_modes/cosio-nonzero-algebraic.mcif').read_text()
    elif case == 'mixed':
        source = CHILD
    else:
        atoms, families = CHILD.split('_iso_displacivemode_number', 1)
        rotation = families.split('_iso_rotationalmode_number', 1)[1]
        rotation = rotation.split('_iso_occupancymode_number', 1)[0]
        source = atoms + '_iso_rotationalmode_number' + rotation
    if experiment is None:
        experiment = (reference.ROOT / 'experiment.edi').read_text()
    experiment = experiment.replace('\ncosio ', f'\n{STRUCTURE} ')
    return reference.project(path, source, experiment)
