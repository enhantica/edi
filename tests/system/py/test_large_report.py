"""The report of a large joint project holds every measured pattern."""

import re
import zipfile
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[3]
TUTORIAL = ROOT / 'website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip'

# Rows of the four measured loops in the tutorial's own files.
POINTS = {'high_angle': 9952, 'low_angle': 5746, 'ninety_degree': 9951, 'sxrd': 147500}


def test_saved_report_counts_every_measured_point(tmp_path):
    with zipfile.ZipFile(TUTORIAL) as archive:
        archive.extractall(tmp_path)
    project = edi.Project.load(next(tmp_path.rglob('project.edi')).parent)
    output = tmp_path / 'report.html'
    # The measured data goes in, and the reflection lists, which are long too, stay out.
    project.report.save_html(output, offline=False, excluded=['reflections'])
    html = output.read_text(encoding='utf-8')
    assert html[-200:].rstrip().endswith('</html>'), 'The saved report is a finished document'
    for bank, points in POINTS.items():
        heading = re.search(rf'<h3\b[^>]*>(?:(?!</h3>).)*\b{bank}\s*</h3>', html, re.DOTALL)
        assert heading, f'The report has a section for {bank}'
        rows = re.compile(r'<tr\b[^>]*>(.*?)</tr>', re.DOTALL)
        end = re.compile(r'<h[23]\b').search(html, heading.end())
        section = rows.finditer(html, heading.end(), end.start() if end else len(html))
        texts = (re.sub(r'<[^>]+>|&nbsp;|&#160;|[\s,]', '', row[1]) for row in section)
        assert f'Points{points}' in texts, f'The section of {bank} counts its {points} points'
