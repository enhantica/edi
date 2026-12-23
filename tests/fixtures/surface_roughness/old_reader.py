"""Run an outcome-only round trip with the unmodified EasyDiffraction 26.20 wheel."""

import argparse
import csv
from importlib.metadata import version
from pathlib import Path

import edi
import gemmi


def result_rows(root):
    with (root / 'analysis/results.csv').open(newline='') as stream:
        return [
            (next(iter(row.values())), row['fit_result.success']) for row in csv.DictReader(stream)
        ]


def read_success(root):
    analysis = (root / 'analysis/analysis.edi').read_text()
    block = gemmi.cif.read_string('data_analysis\n' + analysis).sole_block()
    return block.find_value('_fit_result.success')


def roundtrip(source, target, success):
    expected = result_rows(source)
    assert len(expected) >= 2, 'The new writer publishes multiple actual scan points'
    assert read_success(source) == success, 'The new source has the expected scan outcome'
    edi.Project.load(source).save_as(target)
    assert read_success(target) == success, 'The released reader preserves the saved scan outcome'
    actual = result_rows(target)
    assert actual == expected, 'The released reader preserves the point identities and outcomes'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('success', type=Path)
    parser.add_argument('failure', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    assert version('easydiffraction') == '26.20', 'Verify the reader from the 26.20 release wheel'
    roundtrip(args.success, args.destination / 'success', 'true')
    roundtrip(args.failure, args.destination / 'failure', 'false')


if __name__ == '__main__':
    main()
