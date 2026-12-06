"""Write INSTPRM files with GSAS-II's own WriteInstprm, and read each back with its ReadInstprm.

Run in edi's GSAS-II environment (tools/deps/gsas-ii/pixi.toml):

    pixi run --locked -m tools/deps/gsas-ii/pixi.toml python tests/fixtures/instrument_resolution/gsas2_written/generate.py

The instrument is gsas2_hb2a.instprm. Each file is what GSAS-II writes for a bank argument and an instrument whose
Bank value may differ from it; expected.txt records the bank GSAS-II selects in each and the Bank value it returns.
"""
import io
from pathlib import Path

from GSASII import GSASIIfiles as G2fil

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / 'gsas2_hb2a.instprm'


def instrument(bank_value):
    _, (inst, inst1) = G2fil.ReadInstprm(SOURCE.read_text().splitlines(True), None, {})
    if bank_value is None:
        inst.pop('Bank', None)
    else:
        inst['Bank'] = [bank_value, bank_value, False]
    return inst, inst1


def written(bank, bank_value):
    out = io.StringIO()
    inst, inst1 = instrument(bank_value)
    G2fil.WriteInstprm(out, inst, inst1, {}, bank)
    return out.getvalue()


FILES = {
    # The section header names bank 2; the instrument's own Bank value is 1.
    'section-2-item-1.instprm': written(2, 1.0),
    'section-2-item-2.instprm': written(2, 2.0),
    # A section header without a Bank item.
    'section-2-no-item.instprm': written(2, None),
    # No section: the Bank item names the one bank.
    'no-section-item-3.instprm': written(None, 3.0),
    # Two sections, each written by its own call, their Bank values swapped.
    'two-sections.instprm': written(1, 2.0) + written(2, 1.0),
}

lines = []
for name, text in FILES.items():
    (HERE / name).write_text(text)
    file_lines = text.splitlines(True)
    banks = sorted({int(s.split(':')[0].split()[1]) for s in file_lines if s[0] == '#' and 'Bank' in s}) or [None]
    for bank in banks:
        got, (inst, _) = G2fil.ReadInstprm(file_lines, bank, {})
        value = inst['Bank'][1] if 'Bank' in inst else None
        lines.append(f'{name} bank={got} Bank={value}')
(HERE / 'expected.txt').write_text('\n'.join(lines) + '\n')
print('\n'.join(lines))
