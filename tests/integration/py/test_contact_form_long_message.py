# SPDX-License-Identifier: BSD-3-Clause
"""A message over the feedback service's limit is never cut by the website's Get in touch form.

ADR-0063: the service takes at most 20,000 characters. The form's own script and the wording the
site build takes from the app run on a stand-in page; fetch is a stub, so nothing is sent.
"""

from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.node_runtime import NODE_SECONDS, environment_node

LIMIT = 20_000
ROOT = Path(__file__).resolve().parents[3]

PAGE = r"""
const { readFileSync } = require('node:fs');
const [wording, script, texts] = process.argv.slice(1);
const node = (extra = {}) => {
  const on = {};
  return { dataset: {}, textContent: '', disabled: false, value: '', children: [],
    setAttribute() {}, focus() {}, showModal() { this.open = true; },
    append(...added) { this.children.push(...added); }, after(added) { this.next = added; },
    addEventListener(type, run) { (on[type] ||= []).push(run); },
    async fire(type) { for (const run of on[type] || []) await run({ preventDefault() {} }); },
    ...extra };
};
(async () => {
  const results = [];
  for (const text of JSON.parse(texts)) {
    const button = node(), message = node();
    const elements = Object.assign([message, button], { message });
    const querySelector = name => (name === 'button[type="submit"]' ? button : null);
    const form = node({ elements, querySelector });
    const sent = [];
    const window = { location: { pathname: '/about/community/' } };
    const document = { readyState: 'complete', createElement: () => node(),
                       querySelectorAll: () => [form] };
    const fetch = async (_, request) => {
      sent.push(JSON.parse(request.body).text);
      return { status: 201, text: async () => '{"number":1}' };
    };
    for (const file of [wording, script]) {
      const run = new Function('window', 'document', 'fetch', readFileSync(file, 'utf8'));
      run(window, document, fetch);
    }
    message.value = text;
    await message.fire('input');
    const whileWriting = button.next.textContent;
    await form.fire('submit');
    results.push({ sent, whileWriting, line: button.next.textContent, kept: message.value,
                   notice: Boolean(form.next.open) });
  }
  console.log(JSON.stringify(results));
})();
"""


@pytest.fixture(scope='module')
def wording(tmp_path_factory):
    """The page's assets/feedback-form.js, as the site build writes it from the app's sources."""
    built = tmp_path_factory.mktemp('site')
    (built / 'assets').mkdir()
    sys.path.insert(0, str(ROOT / 'website'))
    try:
        spec = importlib.util.spec_from_file_location('site_build', ROOT / 'website/build.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
    finally:
        sys.path.remove(str(ROOT / 'website'))
    build._write_feedback_form(built)
    return built / 'assets/feedback-form.js'


def send(wording: Path, *texts: str) -> list[dict]:
    """What the form does with each text: written, then Send pressed."""
    script = ROOT / 'website/surfaces/docs/assets/contact-form.js'
    done = subprocess.run(
        [str(environment_node()), '-e', PAGE, str(wording), str(script), json.dumps(texts)],
        check=True,
        capture_output=True,
        encoding='utf-8',
        timeout=NODE_SECONDS,
    )
    return json.loads(done.stdout)


def test_a_long_message_is_refused_and_kept_not_cut(wording):
    # The last character differs, so a cut text cannot pass for the whole one.
    text = 'a' * LIMIT + 'z'
    (result,) = send(wording, text)
    assert result['sent'] == [], 'a message over the limit is not sent, also not cut'
    assert result['kept'] == text, 'the message stays in the form'
    assert not result['notice'], 'nothing says that the message was sent'
    assert str(LIMIT) in result['whileWriting'], 'the limit is named while the user writes'
    assert 'attach' in result['whileWriting'], 'the line says that the text can go as a file'
    assert result['line'] == result['whileWriting'], 'the line is still there after Send'


def test_a_message_up_to_the_limit_is_sent_whole(wording):
    full = 'a' * (LIMIT - 1) + 'z'
    # Blank space around a message is not part of it.
    results = send(wording, 'Hello', full, f'  {full}\n\n')
    assert [result['sent'] for result in results] == [['Hello'], [full], [full]], (
        'a message up to the limit arrives whole'
    )
    assert [result['whileWriting'] for result in results] == ['', '', ''], 'no limit is named'
    assert [result['kept'] for result in results] == ['', '', ''], 'the form is empty again'
    assert all(result['notice'] for result in results), 'the user is told that it was sent'
