"""Copy byte-identical independent returned-scope inputs into edi's isolated fixtures.

The input is the separately committed magnetic_k_set reference directory. Copies
retain its scientific inputs, without importing either product or its test code.
"""

import argparse
import hashlib
import json
from pathlib import Path

FILES = (
    'partial/pure.edi',
    'partial/mixed.edi',
    'in5078/SrCo2Fe16O27.mcif',
    'in5078/SrCo2Fe16O27_Magnetic_0.cif',
    'in5078/manifest.json',
    'in5078/PROVENANCE.md',
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('references', type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    records = {}
    for name in FILES:
        data = (args.references / name).read_bytes()
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        records[name] = hashlib.sha256(data).hexdigest()
    # Closed-form F-cubic special-site parent: four Ni images, the L star's four arms.
    project = root / 'gui/nio'
    (project / 'structures').mkdir(parents=True, exist_ok=True)
    (project / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name nio\n')
    (project / 'structures/parent.edi').write_text("""data_parent
_edi.schema_version 3
_cell.length_a 4.17
_cell.length_b 4.17
_cell.length_c 4.17
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'F m -3 m'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ni1 Ni a 0 0 0 1 0 Biso
""")
    (root / 'returned-hashes.json').write_text(json.dumps(records, indent=2) + '\n')


if __name__ == '__main__':
    main()
