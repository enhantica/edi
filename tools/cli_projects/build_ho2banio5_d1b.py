# SPDX-License-Identifier: BSD-3-Clause
"""Build the Ho₂BaNiO₅ D1B example from the measured FullProf test case.

Run with `python tools/cli_projects/build_ho2banio5_d1b.py`.
"""

from __future__ import annotations

import math
import re
import shutil
import tempfile
from pathlib import Path

import edi

CASE = 'pd-neut-cwl_ho2banio5-d1b'
FOLDER = Path(__file__).resolve().parents[2] / 'docs' / 'user' / 'cli' / CASE
PARENT = 'Ho2BaNiO5'
VECTORS = ['1/2,0,1/2', '-1/2,0,1/2']
PROJECT = f"""\
_edi.schema_version 3

_metadata.name {CASE}
_metadata.title "Ho₂BaNiO₅ [P_a2_1/c] · D1B @ ILL"
_metadata.description "Neutron powder diffraction · two arms of one propagation-vector star"
_metadata.authors .
"""


def nuclear_pcr(source: str) -> str:
    """Extract the Immm phase for the PCR importer."""
    nuclear = source.split('!  Data for PHASE number:   2', 1)[0]
    nuclear, phases = re.subn(r'(?m)^( +1 +5 +)2( +0 +2 +)', r'\g<1>1\2', nuclear)
    nuclear, counts = re.subn(
        r'(?m)^( +)22( +!Number of refined parameters)$', r'\g<1>16\2', nuclear
    )
    if phases != 1 or counts != 1 or nuclear == source:
        msg = 'expected the two-phase Ho2BaNiO5 PCR with 22 free parameters'
        raise ValueError(msg)
    return nuclear


def fullprof_start(source: str) -> dict[tuple[str, int], list[float]]:
    """Read the real Fourier coefficients from the magnetic phase."""
    phase = source.split('!  Data for PHASE number:   2', 1)[1]
    result = {}
    for fields in (line.split() for line in phase.splitlines()):
        if fields and fields[0] in {'Ho', 'Ni'}:
            site, _, basis, arm, *_ = fields
            if basis != arm:
                msg = f'expected basis {arm} on arm {arm}, found {basis} for {site}'
                raise ValueError(msg)
            result[site, int(arm)] = [float(fields[9]), float(fields[10])]
    return result


def seed_amplitudes(
    structure: edi.Structure, coefficients: dict[tuple[str, int], list[float]]
) -> None:
    amplitudes = [
        parameter
        for parameter in structure.parameters
        if (parameter.name, parameter.units) == ('value', 'bohr_magnetons')
    ]
    # The a mirror relates the two domains in the Immm setting. In the selected domain,
    # the representative moments are (-C1, C1, C2) for Ho and (C1, -C1, -C2) for Ni,
    # with y from arm 2. Mode order is -My, Mx, Mz for each site.
    ho_x, ho_z = coefficients['Ho', 1]
    ni_x, ni_z = coefficients['Ni', 1]
    ho_y, _ = coefficients['Ho', 2]
    ni_y, _ = coefficients['Ni', 2]
    for parameter, value in zip(
        amplitudes,
        [
            -ho_y * math.sqrt(8),
            -ho_x * math.sqrt(8),
            ho_z * math.sqrt(8),
            2 * ni_y,
            2 * ni_x,
            -2 * ni_z,
        ],
        strict=True,
    ):
        parameter.value = value
        parameter.free = True
    for site, start in {'HO': (-ho_x, ho_y, ho_z), 'NI': (ni_x, -ni_y, -ni_z)}.items():
        moment = structure.atom_site_moment[site]
        actual = [getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz']
        if any(abs(a - b) > 1e-4 for a, b in zip(actual, start, strict=True)):
            msg = f'the mode basis did not reproduce the FullProf start for {site}: {actual}'
            raise ValueError(msg)


def main() -> None:
    source = (FOLDER / 'data' / 'hob_mk_bas.pcr').read_text(encoding='ascii')
    with tempfile.TemporaryDirectory() as scratch:
        working = Path(scratch)
        shutil.copyfile(FOLDER / 'data' / 'hobk.dat', working / 'hobk.dat')
        pcr = working / 'hobk.pcr'
        pcr.write_text(nuclear_pcr(source), encoding='ascii')
        project = edi.Project.load(str(pcr))
        graph = edi.magnetic_candidate_graph(project, PARENT, VECTORS, ['HO', 'NI'], False)
        (node,) = [
            i
            for i, record in enumerate(graph.nodes)
            if (record['bns'], record['embedding']) == ('14.80', 2)
        ]
        added = edi.add_magnetic_candidates(project, PARENT, graph, [node], False, 'modes')
        (name,) = added['added']
        child = project.structures[name]
        seed_amplitudes(child, fullprof_start(source))

        holmium = child.magnetic_form_factor['Ho']
        holmium.approximation = 'dipole'
        holmium.j2_coefficient = 0.6

        (experiment,) = list(project.experiments)
        experiment.instrument.name = 'D1B'
        experiment.instrument.facility = 'ILL'
        experiment.linked_structures[name].scale.free = True
        # The example keeps only the magnetic child: its parent group and k vectors are in its record.
        experiment.linked_structures.remove(PARENT)
        for constraint in [c.id for c in project.analysis.constraints]:
            project.analysis.constraints.remove(constraint)
        for alias in [a.id for a in project.analysis.aliases]:
            project.analysis.aliases.remove(alias)
        project.structures.remove(PARENT)
        output = working / 'project'
        project.save_as(str(output))
        # Save adds timestamps to the metadata, so write the catalogue record separately.
        (output / 'project.edi').write_text(PROJECT, encoding='utf-8')
        shutil.copytree(output, FOLDER / 'project', dirs_exist_ok=True)


if __name__ == '__main__':
    main()
