"""Read the embedded model and figure elements emitted by the report HTML writer."""

import copy
import json
from html.parser import HTMLParser
from pathlib import Path

from tests.fixtures.native_ui_script.runner import run_javascript


class ReportPage(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=False)
        self.active = False
        self.parts = []
        self.matches = 0
        self.figures = []

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if 'figure' in attributes.get('class', '').split():
            self.figures.append(attributes)
        self.active = tag == 'script' and attributes.get('id') == 'edi-report-model'
        self.matches += int(self.active)

    def handle_endtag(self, tag):
        if tag == 'script':
            self.active = False

    def handle_data(self, data):
        if self.active:
            self.parts.append(data)


def browser_model(document):
    """Provide the emitted inputs to the renderer stand-in."""
    result = run_javascript(
        '__nativeOutput.push(__nativeFixture.reportDocument('
        + json.dumps(json.dumps(document, ensure_ascii=False, allow_nan=False))
        + '));',
        timeout=10,
    )
    if result.returncode:
        raise AssertionError('The actual public report HTML writer must execute: ' + result.stderr)
    parser = ReportPage()
    parser.feed(result.stdout)
    if parser.matches != 1:
        raise AssertionError('The delivered HTML must contain exactly one browser model')
    return {'model': json.loads(''.join(parser.parts)), 'figures': parser.figures}


def complete_schema(authored):
    """Supply schema-only fields for the old partial browser fixture.

    The committed seed is a labelled schema fixture. Authored fields and array
    membership always take priority; it supplies no expected renderer outputs.
    """
    seed = json.loads(
        (
            Path(__file__).resolve().parents[1] / 'report_integer_domain/schema-seed.json'
        ).read_text()
    )

    def fill(value, template):
        if isinstance(value, dict) and isinstance(template, dict):
            return {
                key: fill(value[key], default) if key in value else copy.deepcopy(default)
                for key, default in template.items()
            } | {key: copy.deepcopy(item) for key, item in value.items() if key not in template}
        if isinstance(value, list) and isinstance(template, list) and template:
            return [fill(item, template[0]) for item in value]
        return copy.deepcopy(value)

    return fill(authored, seed)
