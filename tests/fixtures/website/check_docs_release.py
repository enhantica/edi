# SPDX-License-Identifier: BSD-3-Clause
import io
import json
from urllib.error import HTTPError

import pytest

from tools.ci import docs_release

RELEASE = {'tag_name': 'v26.18', 'draft': False, 'prerelease': False}
VERSION = {'version': '26.18', 'tag': 'v26.18', 'commit': 'a' * 40}


@pytest.fixture(autouse=True)
def mock_github(monkeypatch):
    def api(command):
        resource = command[-1]
        if resource == 'repos/enhantica/edi/releases/latest':
            return json.dumps(RELEASE)
        assert resource == 'repos/enhantica/edi/commits/v26.18'
        return json.dumps({'sha': VERSION['commit']})

    monkeypatch.setattr(docs_release.subprocess, 'check_output', api)


@pytest.mark.parametrize(
    ('stamp', 'matches'),
    [
        (VERSION, True),
        ({**VERSION, 'version': '26.17', 'tag': 'v26.17'}, False),
        ({**VERSION, 'commit': 'b' * 40}, False),
    ],
)
def test_audit_compares_the_deployment_to_the_stable_tag(monkeypatch, capsys, stamp, matches):
    def read(url, *, timeout):
        assert url.startswith(f'{docs_release.PUBLIC_VERSION}?check=')
        assert timeout == 10
        return io.BytesIO(json.dumps(stamp).encode())

    monkeypatch.setattr(docs_release, 'urlopen', read)
    if matches:
        docs_release.audit()
        assert f'verified at v26.18 ({VERSION["commit"]})' in capsys.readouterr().out
    else:
        with pytest.raises(SystemExit, match=r'Expected documentation for v26\.18'):
            docs_release.audit()


def test_audit_fails_when_the_host_has_no_stamp(monkeypatch):
    def read(url, *, timeout):
        assert timeout == 10
        raise HTTPError(url, 404, 'Not Found', {}, None)

    monkeypatch.setattr(docs_release, 'urlopen', read)
    with pytest.raises(
        SystemExit, match=r'Cannot verify the public docs for v26\.18: HTTP Error 404'
    ):
        docs_release.audit()
