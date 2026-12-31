"""Write the GSAS-II tables edi's .gpx export needs, from GSAS-II itself.

A .gpx file holds what GSAS-II derives from a phase: the space group's own record
(SpcGroup) and, for a magnetic phase, its generators, spin flips and names (GetGenSym,
GenMagOps, MagSGSym), each site's symmetry code (SytSym) and the element data GSAS-II's
SetupGeneral fills in. GSAS-II's scripts read these as written and do not derive them again, so the
export writes GSAS-II's values. This script, run in the pinned GSAS-II environment
(tools/deps/gsas-ii), takes them from that revision:

    pixi run --manifest-path tools/deps/gsas-ii/pixi.toml python -m tools.gsas_ii.gpx_tables \
        --crysta-groups ../crysta/data/space-groups/space_groups.json.gz \
        data/gsas-ii/tables.json.gz
"""

import argparse
import copy
import gzip
import itertools
import json
from fractions import Fraction
from pathlib import Path

import numpy as np
from GSASII import GSASIIElem, GSASIIspc, atmdata

REVISION = '46b3d7b541d344f9506848c37b35737b1a87ddac'


def _ops(data: dict) -> list[tuple]:
    """Every operation of the group, centring and inversion applied, shifts in 24ths."""
    out = []
    inversions = (1, -1) if data['SGInv'] else (1,)
    for centre in np.asarray(data['SGCen']):
        for sign in inversions:
            for rotation, shift in data['SGOps']:
                r = (sign * np.asarray(rotation)).astype(int)
                t = (sign * np.asarray(shift) + centre) % 1.0
                t24 = tuple(round(v * 24) % 24 for v in t)
                out.append((tuple(r.ravel()), t24))
    return out


def signature(ops: list[tuple]) -> str:
    return ';'.join(
        ','.join(map(str, r)) + ':' + ','.join(map(str, t)) for r, t in sorted(set(ops))
    )


def _crysta_ops(symops: list[str]) -> list[tuple]:
    """The operator strings of crysta ("-x+1/2,y,z") as the same rotation and translation pairs."""
    out = []
    for text in symops:
        rows, shifts = [], []
        for part in text.replace(' ', '').split(','):
            row = [0, 0, 0]
            shift = Fraction(0)
            term = ''
            for ch in part + '+':
                if ch in '+-' and term not in {'', '+', '-'}:
                    sign = -1 if term.startswith('-') else 1
                    body = term.lstrip('+-')
                    if body in {'x', 'y', 'z'}:
                        row['xyz'.index(body)] += sign
                    else:
                        shift += sign * Fraction(body)
                    term = ch
                else:
                    term += ch
            rows.append(row)
            shifts.append(int((shift % 1) * 24) % 24)
        out.append((tuple(v for row in rows for v in row), tuple(shifts)))
    return out


def _json(value):
    if isinstance(value, (np.ndarray, np.generic)):
        return value.tolist()
    if isinstance(value, dict):
        return {str(k): _json(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [_json(v) for v in value]
    return value


def magnetic_records(data: dict) -> dict:
    """GSAS-II's records of the setting's magnetic groups without anti-translations.

    One per choice of spins on the generators other than the identity: the spins, the spin flip
    of each operator of the first centring (GenMagOps), and GSAS-II's names of the group and its
    point group (MagSGSym).
    """
    generators, flags, _ = GSASIIspc.GetGenSym(copy.deepcopy(data))
    centrings = len(data['SGCen'])
    choices = []
    seen = set()
    for spins in itertools.product([1, -1], repeat=len(flags) - 1):
        magnetic = copy.deepcopy(data)
        magnetic['GenSym'], magnetic['GenFlg'] = generators, flags
        magnetic['SGSpin'] = [1, *spins] + [1] * (centrings - 1)
        flips = [int(f) for f in GSASIIspc.GenMagOps(magnetic)[1]]
        flips = flips[: len(flips) // centrings]
        if tuple(flips) in seen:
            continue
        seen.add(tuple(flips))
        choices.append({
            'spins': magnetic['SGSpin'],
            'flips': flips,
            'name': GSASIIspc.MagSGSym(magnetic),
            'point_group': magnetic.get('MagPtGp', ''),
        })
    return {'generators': generators, 'generator_flags': flags, 'choices': choices}


def space_groups(crysta_groups: Path | None) -> list[dict]:
    """GSAS-II's record of each setting, keyed by its operators.

    crysta's own symbols are tried first, so a setting keeps the spelling edi shows where GSAS-II
    reads it (F d -3 m rather than F d 3 m); GSAS-II's lists fill in the rest.
    """
    symbols = []
    wanted = {}
    if crysta_groups:
        with gzip.open(crysta_groups) as stream:
            entries = json.load(stream)
        for entry in entries:
            wanted[signature(_crysta_ops(entry['symop']))] = entry['name_H-M_alt']
            symbols.append(entry['name_H-M_alt'])
            if (
                entry['name_H-M_alt'].startswith('R')
                and entry.get('IT_coordinate_system_code') == 'r'
            ):
                symbols.append(entry['name_H-M_alt'] + ' R')
    for group in GSASIIspc.spglist.values():
        symbols.extend(group)
    for settings in GSASIIspc.altSettingOrtho.values():
        symbols.extend(settings.values())
    symbols.extend(GSASIIspc.spgbyNum[1:])
    seen = {}
    for symbol in symbols:
        if not isinstance(symbol, str) or not symbol.strip():
            continue
        error, data = GSASIIspc.SpcGroup(symbol)
        if error:
            continue
        key = signature(_ops(data))
        if key in seen or (wanted and key not in wanted):
            continue
        seen[key] = {
            'signature': key,
            'sgdata': _json(data),
            'mustrain_names': GSASIIspc.MustrainNames(data),
            'hstrain_names': GSASIIspc.HStrainNames(data),
            'magnetic': _json(magnetic_records(data)),
        }
    return list(seen.values())


def elements() -> dict:
    table = {}
    for name in sorted(atmdata.XrayFF):
        info = GSASIIElem.GetAtomInfo(name)
        if info['Symbol'] != name:
            continue
        base = GSASIIElem.StripValence(name)
        effective = GSASIIElem.GetEFFtable([base])
        info['f_e0'] = (
            float(GSASIIElem.ScatFac(effective[base], 0.0)[0]) if base in effective else 0.0
        )
        info.pop('Lande g', None)
        table[name] = _json(info)
    return table


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('output', type=Path)
    parser.add_argument('--crysta-groups', type=Path)
    args = parser.parse_args()
    tables = {
        'gsas_ii_revision': REVISION,
        'operator_names': {k: list(v) for k, v in GSASIIspc.OprName.items()},
        'site_symmetries': {k: v.strip() for k, v in GSASIIspc.KNsym.items()},
        # For each site symmetry code, which coordinates and anisotropic terms GSAS-II's fit
        # varies and which it joins (GetCSxinel, GetCSuinel): 0 fixed, equal numbers one group
        # led by the first.
        'site_vary': {
            k.strip(): [list(GSASIIspc.GetCSxinel(k)[0]), list(GSASIIspc.GetCSuinel(k)[0])]
            for k in GSASIIspc.NXUPQsym
        },
        'space_groups': space_groups(args.crysta_groups),
        'elements': elements(),
        # The ions GSAS-II has a magnetic form factor for, in its spelling (GetMFtable).
        'magnetic_ions': sorted(atmdata.MagFF),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    text = (json.dumps(tables, indent=None) + '\n').encode('utf-8')
    if args.output.suffix == '.gz':
        # No time stamp in the header, so the same revision gives the same bytes.
        text = gzip.compress(text, mtime=0)
    args.output.write_bytes(text)
    groups, elements_ = len(tables['space_groups']), len(tables['elements'])
    print(f'{groups} space groups, {elements_} elements -> {args.output}')


if __name__ == '__main__':
    main()
