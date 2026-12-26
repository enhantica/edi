"""Actual compiled app receipts refuse stale production and selected SDK inputs."""

import hashlib
from pathlib import Path

import pytest

from tests.fixtures.app_environment.observations import Observations
from tests.fixtures.scan_app.receipt_controls import stale_reuse
from tests.fixtures.scan_screen import harness as screen_harness
from tests.fixtures.thread_selector import harness as selector_harness

HOSTS = {'selector': selector_harness, 'screen': screen_harness}


@pytest.fixture(scope='module')
def compiled_hosts(tmp_path_factory):
    scratch = tmp_path_factory.mktemp('compiled-app-receipts')

    def observe(key):
        kind, backend = key
        receipt, path = HOSTS[kind].compiled_receipt(backend, scratch / kind / backend)
        assert receipt['backend'] == backend, (
            'Compiled app receipts retain their actual selected host backend'
        )
        assert receipt['production'] == receipt['compiled_inputs']['production'], (
            'Compiled app receipts agree with their validated current production inputs'
        )
        binary = hashlib.sha256(Path(receipt['executable']).read_bytes()).hexdigest()
        assert binary == receipt['binary'], (
            'Compiled app receipts retain their actual built host executable'
        )
        return receipt, path

    return Observations(observe)


@pytest.mark.parametrize('kind', HOSTS)
@pytest.mark.parametrize('backend', ['desktop', 'browser'])
@pytest.mark.parametrize('seam', ['entry', 'sdk-header', 'sdk-source', 'sdk-library'])
def test_real_host_receipt_refuses_stale_compiled_inputs(
    compiled_hosts, kind, backend, seam, tmp_path, monkeypatch
):
    receipt, path = compiled_hosts[kind, backend]
    stale_reuse(HOSTS[kind], receipt, backend, seam, tmp_path, monkeypatch, receipt_path=path)
