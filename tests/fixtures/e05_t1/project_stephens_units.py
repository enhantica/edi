"""Express the captured LaMnO₃ fit coefficients in Å⁻⁴."""

from decimal import Decimal
from pathlib import Path

CAPTURES = {
    'pd-neut-cwl_lamn-3t2.record': {
        'S040.value': '1629.426111',
        'S040.uncertainty': '209.2953196',
    },
    'pd-neut-tof_lamn-pol-str.record': {
        'S004.value': '14.12781346',
        'S004.uncertainty': '177.2943386',
        'S022.value': '2343.761764',
        'S022.uncertainty': '903.3692629',
        'S040.value': '2914.781081',
        'S040.uncertainty': '690.9140626',
    },
}
PARAMETER_CELLS = (
    ('1629.4261109700672', '209.29531961503056'),
    ('14.127813464561527', '177.2943385807937'),
    ('2343.761763775865', '903.3692629142993'),
    ('2914.7810807885326', '690.9140626043139'),
)
PATTERN_INPUT_DIGESTS = (
    (
        'be8309c6533735432b6d140af833d34ecd6f5d44b5a3a53d966681520a99fbcc',
        'ed93e6a3bc669eaf909529a3bae2d91fcbb2a9149b496cfb277ee8499270a7eb',
    ),
    (
        '0e6936cba122f72493d551db75d0f6d478811851b8dce469e76711af627f29eb',
        'd6c76d91ff835cd1a60352403926b7a4583cc049d0c961f3b874d644083d7fd1',
    ),
)
SCALE = Decimal('4e-12')
FORMATS = {
    '.json': '"{key}": "{value}"',
    '.hpp': '{{"{key}","{value}"}}',
    '.record': '{key}={value}\n',
}


def _replace_cell(data: bytes, before: str, after: str, *, inverse: bool) -> bytes:
    if inverse:
        before, after = after, before
    expected = before.encode()
    if data.count(expected) != 1:
        raise ValueError(f'The capture must contain exactly one cell {before}')
    return data.replace(expected, after.encode(), 1)


def project(name: str, data: bytes, *, inverse: bool = False) -> bytes:
    """Keep the original capture bytes recoverable for the report history check."""
    file = Path(name).name
    if file in CAPTURES:
        captures = [CAPTURES[file]]
    elif file in {'cli.json', 'cli.hpp'}:
        captures = CAPTURES.values()
    else:
        return data
    template = FORMATS[Path(file).suffix]
    for fields in captures:
        for field, old in fields.items():
            key = 'param.microstructure_strain_coefficient.' + field
            new = f'{Decimal(old) * SCALE:.9e}'
            before = template.format(key=key, value=old)
            after = template.format(key=key, value=new)
            data = _replace_cell(data, before, after, inverse=inverse)
    if file == 'cli.json':
        for pair in PARAMETER_CELLS:
            for kind, old in zip(('value', 'uncertainty'), pair, strict=True):
                new = str(Decimal(old) * SCALE).lower()
                data = _replace_cell(data, f'"{kind}": {old}', f'"{kind}": {new}', inverse=inverse)
        for old, new in PATTERN_INPUT_DIGESTS:
            data = _replace_cell(
                data,
                f'"experiments/pattern.edi": "{old}"',
                f'"experiments/pattern.edi": "{new}"',
                inverse=inverse,
            )
    return data


if __name__ == '__main__':
    directory = Path(__file__).resolve().parent
    for file in ('cli.json', 'cli.hpp', *CAPTURES):
        path = directory / file
        path.write_bytes(project(file, path.read_bytes()))
