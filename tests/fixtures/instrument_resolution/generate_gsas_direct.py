"""Generate direct profiles without changing either of GSAS-II's kernels."""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from generate_gsas_reference import simulate


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    output = parser.parse_args().output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    tof_size, tof_strain = 10.0, 3.0
    cases = [
        simulate(output, 'hb2a-low-axial.instprm', 1, (25.0, 115.0), 4501),
        simulate(
            output,
            'hrpd-gaussian.prm',
            1,
            (25.0, 110.0),
            5000,
            specimen=(tof_size, tof_strain),
        ),
    ]
    cases[1].update(size_um=tof_size, microstrain_ppm=tof_strain)
    (output / 'manifest.json').write_text(json.dumps(cases, indent=2) + '\n')


if __name__ == '__main__':
    main()
