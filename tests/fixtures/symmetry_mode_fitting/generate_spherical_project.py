"""Generate the native-fit interchange specimen with crysta's real project writer.

Run with crysta's Python environment and its checkout on PYTHONPATH. The
independent target comes from crysta's closed-form monoclinic powder fixture.
"""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

import crysta

from tests.fixtures.symmetry_mode_fitting import cell_moment


def generate(destination):
    with TemporaryDirectory() as work:
        source = cell_moment.project(Path(work) / 'input')
        project = crysta.Project.load(source)
        project.structure.atom_site_moment['A']._set_spherical_form(spherical=True)
        project.structure.cell.angle_beta.free = True
        modulus = next(
            parameter
            for parameter in project.structure.parameters
            if parameter.name == 'spherical_modulus'
        )
        modulus.free = True
        project.analysis.fit()
        project.save_as(destination)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    generate(parser.parse_args().destination)
