"""Freeze hand-derived decimal and renderer seam values; no product imports."""

import json
from pathlib import Path

REFERENCE = {
    'provenance': {
        'uncertainty': 'https://www.iucr.org/resources/commissions/crystallographic-nomenclature/statdes/recomm.html',
        'reader': 'Correctly rounded decimal conversion: float(digits + '
        'e-minus-decimals); zero and absent are distinct',
        'json': 'https://www.rfc-editor.org/rfc/rfc8259',
        'plotly': 'https://plotly.com/javascript/reference/',
        'quaternion': 'https://threejs.org/docs/pages/Quaternion.html',
        'drawing': 'Existing core presentation and drawing contracts; '
        'closed-form deltas, height shares and quaternion rotation',
    },
    'formats': [
        ('1.54249', '0.01532', 'iucr_19', '1.542(16)'),
        ('2.16352', '0.00481', 'iucr_19', '2.164(5)'),
        ('2.16352', '0.00481', 'iucr_99', '2.1635(49)'),
        ('0.4637', '0.0196', 'iucr_19', '0.46(2)'),
        ('0.4637', '0.0196', 'iucr_99', '0.464(20)'),
        ('54912', '1234', 'iucr_19', '54900(1300)'),
        ('0', '0.0123', 'iucr_19', '0.000(13)'),
        ('-0.02134', '0.00151', 'iucr_19', '-0.0213(16)'),
        ('3.88', '1e20', 'iucr_19', '0(100000000000000000000)'),
        ('0.0023', '0.025', 'iucr_19', '0.0023(300)'),
        ('0.0001', '0.02', 'iucr_19', '0.00010(2000)'),
        ('-0.0001', '0.02', 'iucr_19', '-0.00010(2000)'),
        ('0.0001', '0.02', 'iucr_99', '0.00010(2000)'),
        ('-0.0001', '0.02', 'iucr_99', '-0.00010(2000)'),
        ('0', '0.02', 'iucr_99', '0.000(20)'),
        ('0.01', '5', 'iucr_99', '0.010(5000)'),
        ('0.000000017', '0.0036', 'iucr_99', '0.000000017(3600000)'),
        ('1e-17', '0.0036', 'iucr_99', '0.0000(36)'),
        ('0.000005', '5', 'iucr_99', '0.0000050(50000000)'),
        ('-0.0000051', '5', 'iucr_99', '-0.0000051(50000000)'),
        ('-0.0000049', '5', 'iucr_99', '-0.0000049(50000000)'),
        ('0.01', '50000', 'iucr_99', '0.010(50000000)'),
        # own two digits * 10^12 against the written s.u.: 5.0 and 5.1 to 5, then 4.9 to 5
        ('0.000000000005', '5', 'iucr_99', '0.0000000000050(50000000000000)'),
        ('-0.0000000000051', '5', 'iucr_99', '-0.0000000000051(50000000000000)'),
        ('-0.0000000000049', '5', 'iucr_99', '0.0(50)'),
        # 5.02 is above 5.01, but the pair is judged as written: 5.0 to 5.1
        ('0.00000000000502', '5.01', 'iucr_99', '0.0(51)'),
        # the longest brackets of two and of one s.u. digit: 14 digits
        ('0.0000000000099', '9.9', 'iucr_99', '0.0000000000099(99000000000000)'),
        ('0.0000000000031', '2.5', 'iucr_19', '0.0000000000031(30000000000000)'),
        ('0.0000000000029', '2.5', 'iucr_19', '0(3)'),
        ('0.0996', '5', 'iucr_99', '0.1(50)'),
        ('123.4', '99000', 'iucr_99', '120(99000)'),
        ('-0.0006', '0.02', 'iucr_99', '-0.001(20)'),
        ('3.88', '0.0123', 'iucr_19', '3.880(13)'),
        ('0.0023', '0.019', 'iucr_19', '0.002(19)'),
        ('0.0000001', '2.5', 'iucr_19', '0.00000010(300000000)'),
        ('0.000000000001', '0.0000000001', 'iucr_19', '0.0000000000010(1000)'),
        (
            '0',
            '2e-310',
            'iucr_19',
            '0.0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000(2)',
        ),
        ('1.2345', '0.015', 'iucr_19', '1.235(15)'),
        ('-1.2345', '0.015', 'iucr_19', '-1.235(15)'),
        ('10.30925', '0.00157', 'iucr_19', '10.3093(16)'),
    ],
    'readers': [
        (300, '3', '3e-300'),
        (309, '3', '3e-309'),
        (324, '5', '5e-324'),
        (330, '1', None),
        (330, '0', '0'),
        (330, '', None),
    ],
    'correlations': [
        [0.9449, '0.94'],
        [0.9512, '0.951'],
        [-0.0234, '-0.023'],
        [1, '1.00'],
        [-0.99987, '-1.00'],
    ],
    'hostile_title': 'Co"Si" <b>&amp;</b></script><script>alert(1)</script>\u2028\u2029',
    'authors': "Ada Lovelace; Émile O'Brien",
    'pattern_seam': {
        'height': 600,
        'measured': {'y': 100, 'bar_low': 90, 'bar_high': 112},
        'measured_colour': '#0c2238',  # Independent RGB (12, 34, 56).
        'error_minus': 10,
        'error_plus': 12,
        'fixed_bragg_px': 36,
        'stretch': {'main': 0.7, 'residual': 0.3},
        'plot_body': 'Viewport height less the plot margins; the fixed pane retains its pixels',
        'gap': [None, None],
        'second_phase_style': 'bragg.1',
    },
    'drawing_seam': {
        'quaternion_wxyz': [0.7071067811865476, 0, 0, -0.7071067811865476],
        'quaternion_xyzw': [0, 0, -0.7071067811865476, 0.7071067811865476],
        'direction': [0, 0, 1],
        'up': [0, 1, 0],
        'bond_axis': [1, 0, 0],
        # Column-major Rz(-90 degrees) times scale (.2, 1.5, .2), then translation.
        'world_matrix': [0, -0.2, 0, 0, 1.5, 0, 0, 0, 0, 0, 0.2, 0, 1.25, 2.5, 3.75, 1],
    },
    'd_axis': {'wavelength': 1.87, 'two_theta': 30},
}

if __name__ == '__main__':
    Path(__file__).with_name('reference.json').write_text(
        json.dumps(REFERENCE, ensure_ascii=False, indent=2) + '\n', encoding='utf-8'
    )
