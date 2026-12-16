# SPDX-License-Identifier: BSD-3-Clause
"""The browser storage writer, run as shipped over a small in-memory file system."""

import json
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).parents[1]
HARNESS = """
const [writer, short] = JSON.parse(require('node:fs').readFileSync(0, 'utf8'));
const files = new Map(), open = new Set();
const folder = prefix => ({
    kind : 'directory',
    getDirectoryHandle : async name => folder(prefix + name + '/'),
    getFileHandle : async name => ({
        createSyncAccessHandle : async () => {
            const path = prefix + name;
            open.add(path);
            return {
                truncate : () => files.set(path, ''),
                write : data => {
                    const taken = path === 'place/' + short ? data.byteLength - 1 : data.byteLength;
                    files.set(path, Buffer.from(data.subarray(0, taken)).toString());
                    return taken;
                },
                flush : () => {},
                close : () => open.delete(path),
            };
        },
    }),
    entries : async function*() {},
});
Object.defineProperty(globalThis, 'navigator', {value : {storage : {getDirectory : async () => folder('')}}});
globalThis.postMessage = message => {
    if (message.phase === 'retention') {
        onmessage({data : {id : message.id, phase : 'retention', paths : []}});
        return;
    }
    console.log(JSON.stringify({answer : message, files : Object.fromEntries(files), open : [...open]}));
};
(0, eval)(writer);
const text = value => new TextEncoder().encode(value);
onmessage({data : {id : 1, parts : ['place'], files : [['project.edi', text('project')], ['scans/a.xye', text('points')]]}});
"""


def written(short: str) -> dict:
    """What the writer of web_storage.cpp answers when the file named `short` takes one byte too few."""
    source = (ROOT / 'app/src/web_storage.cpp').read_text(encoding='utf-8')
    writer = re.search(r'const writerMain = (\(\) => \{.*?\n    \});\n', source, re.DOTALL)
    assert writer, 'the writer is in web_storage.cpp'
    node = shutil.which('node')
    assert node, 'node comes with the pixi environment'
    result = subprocess.run(
        [node, '-e', HARNESS],
        input=json.dumps([f'({writer[1]})();', short]),
        capture_output=True,
        text=True,
        check=True,
        timeout=30,
    )
    return json.loads(result.stdout)


def test_a_complete_write_is_saved() -> None:
    """Every file holds its bytes and the writer says so."""
    result = written('')
    assert result['answer'] == {'id': 1, 'ok': True}
    assert result['files'] == {'place/project.edi': 'project', 'place/scans/a.xye': 'points'}
    assert result['open'] == []


@pytest.mark.parametrize('short', ['project.edi', 'scans/a.xye'])
def test_a_short_write_is_refused(short: str) -> None:
    """A file written in part fails the save, names the file and leaves no file locked."""
    result = written(short)
    assert result['answer']['ok'] is False
    assert short in result['answer']['message']
    assert result['open'] == []
