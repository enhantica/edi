"""Native-generated offline HTML keeps open style metadata through real browser rendering."""

import hashlib
import json
import os
import re
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.report_evolution.observe_browser import observe
from tests.integration.py.test_report_html_text import Contents
from tests.integration.py.test_report_option_resolution import external_scripts
from tests.unit.py.test_report_collection_domain import model

ROOT = Path(__file__).resolve().parents[3]
WEBGL_CONTEXT_ERROR = 'Error: Error creating WebGL context.'
# The released bytes, by their upstream archives; the paths are relative to the data folder.
LIBRARIES = {
    name.removeprefix('data/'): row['sha256']
    for name, row in json.loads(
        (ROOT / 'tests/fixtures/report_transport/vendor.json').read_text(encoding='utf-8')
    ).items()
    if name.endswith('.js')
}


class BrowserWebGLContextError(AssertionError):
    """The browser could not create the WebGL context for the report."""


def library_state():
    return {
        name: hashlib.sha256((ROOT / 'data' / name).read_bytes()).hexdigest() for name in LIBRARIES
    }


def received(output):
    """The text sent in pieces, whole or not at all."""
    marker = 'E11_REPORT_NATIVE_HTML '
    parts = re.findall(r'\b' + marker + r'("(?:[^"\\\r\n]++|\\.)*+")\s*$', output, re.MULTILINE)
    assert parts and len(parts) == output.count(marker), 'No piece of the page is cut'
    sent = re.findall(r'\bE11_REPORT_NATIVE_HTML_PIECES (\d+) (\d+)\s*$', output, re.MULTILINE)
    assert len(sent) == 1, 'The page is sent once and to its end'
    units = b''.join(json.loads(part).encode('utf-16-le', 'surrogatepass') for part in parts)
    assert [len(parts), len(units) // 2] == [int(value) for value in sent[0]], (
        'Every piece of the page arrives, with its whole length'
    )
    return units.decode('utf-16-le')


def native_html(tmp_path, document):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'Native report codec requires the actual built Qt test host'
    source = json.dumps(document, ensure_ascii=True, allow_nan=False)
    (tmp_path / 'input.json').write_text(source, encoding='utf-8')
    before = {
        'runner': str(runner.resolve()),
        'runner_sha256': hashlib.sha256(runner.read_bytes()).hexdigest(),
        'libraries': library_state(),
        'input_sha256': hashlib.sha256(source.encode()).hexdigest(),
    }
    assert len(LIBRARIES) == 3, 'The report embeds plotly, three.js and its orbit controls'
    assert before['libraries'] == LIBRARIES, 'The explicit offline inputs are the pinned libraries'
    case = tmp_path / 'tst_native_report_codec.qml'
    case.write_text(
        'import QtQuick\nimport QtTest\nimport ReportBoundaryAcceptance 1.0\n'
        'TestCase { name: "NativeReportCodec"; when: windowShown; '
        'function test_native_html() { '
        'verify(Qt.isQtObject(BoundaryProof)); '
        'const source = ' + json.dumps(source, ensure_ascii=True) + '; '
        'const html = BoundaryProof.htmlFromJson(source, '
        + json.dumps(str(ROOT / 'data'), ensure_ascii=True)
        + '); verify(typeof html === "string" && html.length > 0); '
        'const receipt = JSON.stringify({html:html, name:JSON.parse(source).name}); '
        # Qt Test cuts a line of the log at 2 MB, and the page is about that long.
        'let pieces = 0; '
        'for (let at = 0; at < receipt.length; at += 500000, ++pieces) '
        'console.log("E11_REPORT_NATIVE_HTML " + JSON.stringify(receipt.slice(at, at + 500000))); '
        'console.log("E11_REPORT_NATIVE_HTML_PIECES " + pieces + " " + receipt.length); '
        '}}\n',
        encoding='utf-8',
    )
    result = subprocess.run(
        [str(runner), '-input', str(case), 'NativeReportCodec::test_native_html', '-o', '-,txt'],
        capture_output=True,
        text=True,
        check=False,
        timeout=15,
        env={
            **os.environ,
            'QT_QPA_PLATFORM': os.environ.get('QT_QPA_PLATFORM', 'offscreen'),
            'QT_QUICK_BACKEND': os.environ.get('QT_QUICK_BACKEND', 'software'),
        },
    )
    (tmp_path / 'qt.stdout').write_text(result.stdout, encoding='utf-8')
    (tmp_path / 'qt.stderr').write_text(result.stderr, encoding='utf-8')
    output = result.stdout + result.stderr
    (tmp_path / 'identity.json').write_text(json.dumps(before, indent=2), encoding='utf-8')
    assert hashlib.sha256(runner.read_bytes()).hexdigest() == before['runner_sha256'], (
        'The same built host produced this receipt'
    )
    assert library_state() == before['libraries'], (
        'The owned offline library bytes remain unchanged'
    )
    assert result.returncode == 0, 'Actual native HTML production completes: ' + output
    assert (
        len(
            re.findall(
                r'^PASS\s*:\s*(?:edi_app::)?NativeReportCodec::test_native_html\(\)\s*$',
                output,
                re.MULTILINE,
            )
        )
        == 1
    ), 'Exactly one actual Qt producer completes'
    assert not re.search(r'^(?:FAIL!|SKIP|QFATAL|QWARN|QSYSTEM)\s*:', output, re.MULTILINE), (
        'Unrelated Qt failures or warnings cannot qualify this ordinary producer'
    )
    receipt = json.loads(received(output))
    assert set(receipt) == {'name', 'html'} and receipt['name'] == document['name'], (
        'The payload belongs to this authored input rather than another report'
    )
    (tmp_path / 'native.html').write_text(receipt['html'], encoding='utf-8')
    return receipt['html']


def test_native_offline_html_renders_with_collision_shaped_style_metadata(tmp_path):
    document = model()
    document['name'] = 'native-codec-style-boundary'
    background = [row for row in document['structure_styles'] if row['key'] == 'background']
    assert len(background) == 1, 'The existing style table supplies one real background row'
    background[0].update(light='#ff0000', dark='#ff0000')
    for key in ('edi_renderer_number', 'edi_renderer_number.extra', '__proto__', 'constructor'):
        document['structure_styles'].append({
            'key': key,
            'light': '#123456',
            'dark': '#abcdef',
            'value': 0.375,
        })
    text = native_html(tmp_path, document)
    contents = Contents()
    contents.feed(text)
    assert contents.model is not None, 'The actual native HTML carries its inert model element'
    payload = json.loads(contents.model)
    assert payload['name'] == document['name'] and payload['schema_version'] == 1, (
        'The native HTML payload belongs to this exact authored model and public schema'
    )
    assert payload['structure_styles'] == document['structure_styles'], (
        'Every original and collision-shaped style record reaches the actual native HTML whole'
    )
    assert not external_scripts(text), (
        'The native writer genuinely embeds its supplied offline libs'
    )
    pages = observe(text, require_structure_rendering=True)
    (tmp_path / 'browser.json').write_text(json.dumps(pages, indent=2), encoding='utf-8')
    assert set(pages) == {'wide', 'narrow'}, (
        'The existing browser observes both original viewports'
    )
    for page in pages.values():
        if page['errors'] == [WEBGL_CONTEXT_ERROR]:
            continue
        assert page['errors'] == [] and page['ready'], (
            'The actual native HTML codec and renderer complete without browser errors'
        )
        assert len(page['structures']) == len(document['structures']), (
            'Every actual native structure figure is observed'
        )
        for structure in page['structures']:
            assert any(
                canvas['width'] > 0
                and canvas['height'] > 0
                and canvas['draws'] > 0
                and any(
                    # The browser's colour conversion may round the last digit.
                    colour[:3] == pytest.approx([1, 0, 0], abs=1e-6)
                    for colour in canvas['clearColours']
                )
                for canvas in structure['canvases']
            ), 'The real native canvas draws using the authored original background style'
    if any(page['errors'] for page in pages.values()):
        raise BrowserWebGLContextError(WEBGL_CONTEXT_ERROR)


@pytest.mark.parametrize('damage', ['cut-middle', 'lost-middle', 'lost-end', 'sent-twice'])
def test_page_reader_refuses_a_page_that_is_not_whole(damage):
    text = json.dumps(
        {'name': 'page', 'html': 'a' * 40 + '\U0001f600' + 'b' * 40}, ensure_ascii=False
    )
    pieces = [text[at : at + 20] for at in range(0, len(text), 20)]
    lines = ['QDEBUG : qml: E11_REPORT_NATIVE_HTML ' + json.dumps(piece) for piece in pieces]
    end = f'QDEBUG : qml: E11_REPORT_NATIVE_HTML_PIECES {len(pieces)} {len(text) + 1}'
    assert received('\n'.join([*lines, end])) == text, 'Page reader control: a whole page is read'
    if damage == 'cut-middle':
        # Qt drops the end of the line and its line break.
        lines[2:4] = [lines[2][:-8] + 'PASS   : ' + lines[3]]
    elif damage == 'lost-middle':
        del lines[2]
    elif damage == 'sent-twice':
        lines += [*lines, end]
    changed = '\n'.join(lines if damage == 'lost-end' else [*lines, end])
    with pytest.raises(AssertionError, match='page'):
        received(changed)
