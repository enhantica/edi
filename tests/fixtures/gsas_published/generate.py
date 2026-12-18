"""Freeze APS GPX inputs and saved values from the pinned GSAS-II reader.

Pass the gsas-ii directory at software-examples a665aa57f and the output
archive. Run with tools/deps/gsas-ii's Python from the edi root. The optional
upstream git tree response verifies the publisher's blob IDs during generation.
"""

import argparse
import gzip
import hashlib
import io
import json
import pickletools
import struct
import tarfile
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from GSASII.GSASIIscriptable import G2Project

READER = '46b3d7b541d344f9506848c37b35737b1a87ddac'
TUTORIALS = '494c2700cde7c92591e328fdce1515c662cf11ab'
ARCHIVE = 'a665aa57f'
SNAPSHOT = 'advancedphotonsource.github.io_2026-11-19'
CASES = (
    'Magnetic-I/data/LaCaMnO3 base.gpx',
    'Magnetic-I/data/LaMnO3 base.gpx',
    'Magnetic-III/data/Ba6Co6.gpx',
    'Magnetic-IV/data/PrSrMnO3.gpx',
    'Magnetic-IV/data/PrSrMnO3 - Copy.gpx',
    'Magnetic-IV/data/RT PrSrMnO3.gpx',
    'Magnetic-V/data/Mn3O4 10K.gpx',
    'RigidBody/data/distort1.gpx',
    'SimpleMagnetic/data/LaCaMnO3.gpx',
    'SimpleMagnetic/data/LaCaMnO3 bbb.gpx',
    'SimpleMagnetic/data/LaCaMnO3 brr.gpx',
    'SimpleMagnetic/data/LaCaMnO3 rbr.gpx',
    'SimpleMagnetic/data/LaCaMnO3 rrb.gpx',
    'SimpleMagnetic/data/LaMnO3-try1.gpx',
)
PBSO4 = 'references/pbso4-cw/starting.gpx'
RIGID_BODY = 'RigidBody/data/distort1.gpx'
PATH_METADATA = {'LastSavedAs': 'distort1.gpx', 'title': 'distort1.gpx', 'Mydir': '.'}
INSTRUMENT_FIELDS = (
    'Lam',
    'Lam1',
    'Lam2',
    'I(L2)/I(L1)',
    'Zero',
    'U',
    'V',
    'W',
    'X',
    'Y',
    'Z',
    'SH/L',
    '2-theta',
    'difC',
    'difA',
    'alpha',
    'beta-0',
    'beta-1',
    'sig-0',
    'sig-1',
    'sig-2',
)


def saved_phase(phase):
    general = phase.data['General']
    cx, ct, _, cia = general['AtomPtrs']
    result = {
        'name': phase.name,
        'type': general['Type'],
        'cell': general['Cell'][1:8],
        'space_group': general['SGData']['SpGrp'],
        'cell_adjustable': bool(general['Cell'][0]),
        'atoms': [
            {
                'id': atom[0],
                'species': atom[ct],
                'xyz_occ': atom[cx : cx + 4],
                'uiso': atom[cia + 1],
                'adp_kind': atom[cia],
                'flags': atom[2],
            }
            for atom in phase.data['Atoms']
        ],
    }
    if general['Type'] == 'magnetic':
        result['moments'] = {atom[0]: atom[cx + 4 : cx + 7] for atom in phase.data['Atoms']}
        result['d_min'] = general.get('MagDmin')
    return result


def saved_bank(bank, model):
    record = bank.data
    instrument = record['Instrument Parameters'][0]
    x, y, weights = [np.asarray(column) for column in record['data'][1][:3]]
    low, high = record['Limits'][1]
    fits = (x >= low) & (x <= high) & (weights > 0)
    for lower, upper in record['Limits'][2:]:
        fits &= (x < lower) | (x > upper)
    sample_scale, scale_adjustable = record['Sample Parameters']['Scale']
    return {
        'name': bank.name,
        'type': instrument['Type'][1],
        'instrument': {key: instrument[key][1] for key in INSTRUMENT_FIELDS if key in instrument},
        'observations': np.column_stack((x, y, weights)).tolist(),
        'fitted': np.flatnonzero(fits).tolist(),
        'sample_scale': [float(sample_scale), bool(scale_adjustable)],
        'phase_scales': {
            phase.name: [float(link['Scale'][0]), bool(link['Scale'][1])]
            for phase in model.phases()
            if (link := phase.data['Histograms'].get(bank.name)) and link.get('Use', True)
        },
    }


def fields(path):
    model = G2Project(gpxfile=str(path))
    return {
        'phases': [saved_phase(phase) for phase in model.phases()],
        'banks': [saved_bank(bank, model) for bank in model.histograms()],
    }


def scrub_rigid_body_paths(raw):
    """Replace three path metadata values without serializing any model data."""
    stream = io.BytesIO(raw)
    edits = {}
    seen = set()
    while stream.tell() < len(raw):
        ops = list(pickletools.genops(stream))
        if ops[0][0].name != 'PROTO' or ops[0][1] != 2:
            raise ValueError('The original GPX must use unframed pickle protocol two')
        for index in range(2, len(ops)):
            op, value, offset = ops[index]
            key = ops[index - 2][1]
            if op.name != 'BINUNICODE' or not value.startswith('/') or key not in PATH_METADATA:
                continue
            if key in seen:
                raise ValueError(f'The GPX repeats path metadata field {key}')
            seen.add(key)
            replacement = PATH_METADATA[key].encode()
            end = offset + 5 + len(value.encode())
            edits[offset] = (end, b'X' + struct.pack('<I', len(replacement)) + replacement)
    if seen != PATH_METADATA.keys():
        raise ValueError('The original GPX must contain the three documented path fields')
    result = bytearray(raw)
    for offset, (end, payload) in reversed(edits.items()):
        result[offset:end] = payload
    return bytes(result)


def verified_payload(name, raw, reference):
    if name != RIGID_BODY:
        return raw
    reference['upstream_sha256'] = hashlib.sha256(raw).hexdigest()
    payload = scrub_rigid_body_paths(raw)
    with TemporaryDirectory() as work:
        candidate = Path(work) / 'distort1.gpx'
        candidate.write_bytes(payload)
        if fields(candidate) != {key: reference[key] for key in ('phases', 'banks')}:
            raise ValueError('The path metadata must leave the saved GSAS-II model unchanged')
    return payload


def add_member(archive, name, data):
    member = tarfile.TarInfo(name)
    member.size = len(data)
    archive.addfile(member, io.BytesIO(data))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('corpus', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--tutorial-tree', type=Path)
    args = parser.parse_args()
    blobs = {}
    if args.tutorial_tree:
        tree = json.loads(args.tutorial_tree.read_text())
        if tree['sha'] != TUTORIALS or tree['truncated']:
            raise ValueError('Expected the complete pinned APS tutorial Git tree')
        blobs = {entry['path']: entry['sha'] for entry in tree['tree']}
    lock = Path('tools/deps/gsas-ii/pixi.lock')
    provenance = {
        'gsas_ii': READER,
        'tutorials': TUTORIALS,
        'software_examples': ARCHIVE,
        'lock_sha256': hashlib.sha256(lock.read_bytes()).hexdigest(),
    }
    with (
        args.output.open('wb') as output,
        gzip.GzipFile(filename='', mode='wb', fileobj=output, mtime=0) as zipped,
        tarfile.open(fileobj=zipped, mode='w') as archive,
    ):
        for name in (*CASES, PBSO4):
            source = args.corpus / (name if name == PBSO4 else f'{SNAPSHOT}/{name}')
            raw = source.read_bytes()
            if blobs and name != PBSO4:
                blob = hashlib.sha1(f'blob {len(raw)}\0'.encode() + raw, usedforsecurity=False)
                if blob.hexdigest() != blobs[name]:
                    raise ValueError(f'{name} does not match the upstream GPX blob')
            reference = {
                'source': name,
                'sha256': hashlib.sha256(raw).hexdigest(),
                **fields(source),
            }
            payload = verified_payload(name, raw, reference)
            reference['sha256'] = hashlib.sha256(payload).hexdigest()
            add_member(archive, name, payload)
            add_member(
                archive,
                f'{name}.json',
                json.dumps(reference, separators=(',', ':'), allow_nan=False).encode(),
            )
        add_member(archive, 'provenance.json', json.dumps(provenance).encode())


if __name__ == '__main__':
    main()
