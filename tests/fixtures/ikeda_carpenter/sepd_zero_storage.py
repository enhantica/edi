"""Export the small-kappa FullProf Si SEPD reference at two separated silicon peaks."""

import argparse
import hashlib
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = ROOT / 'knowledge/verification/fullprof/pd-neut-tof_si-sepd_ikeda-carpenter'
STEM = 'arg_si_ic'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fp2k', type=Path, help='FullProf 8.40 executable')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        pcr = (REFERENCE / f'{STEM}.pcr').read_text(encoding='utf-8')
        if pcr.count('75.321373') != 1:
            parser.error('the reference PCR must contain exactly one fitted-state Kappa value')
        (work / f'{STEM}.pcr').write_text(pcr.replace('75.321373', '0.000100'), encoding='utf-8')
        (work / f'{STEM}.dat').write_bytes((REFERENCE / f'{STEM}.dat').read_bytes())
        run = subprocess.run(
            [args.fp2k.resolve()],
            input=f'{STEM}\n\nn\n\n\n',
            text=True,
            cwd=work,
            check=True,
            capture_output=True,
        )
        if 'Version 8.40' not in run.stdout:
            parser.error('the reference requires the FullProf 8.40 executable')
        profile = (work / f'{STEM}.prf').read_text(encoding='utf-8')

    section = profile.split('BEGIN\n', 1)[1].split('END', 1)[0]
    profile_hash = hashlib.sha256(section.encode()).hexdigest()
    export = Path(__file__).with_suffix('.tsv')
    with export.open('w', encoding='utf-8') as output:
        output.write(
            '# FullProf 8.40, arg_si_ic.pcr with Kappa = 0.000100\n'
            f'# Full arg_si_ic.prf data block SHA-256: {profile_hash}\n'
            '# TOF (us)\tIcalc\n'
        )
        for line in section.splitlines():
            tof, _, icalc, *_ = line.split()
            x = float(tof)
            if 14180 <= x < 14560 or 23200 <= x < 23700:
                output.write(f'{tof}\t{icalc}\n')


if __name__ == '__main__':
    main()
