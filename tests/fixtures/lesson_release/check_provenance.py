# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the release receipt with synthetic metadata and no native build."""

from __future__ import annotations

import hashlib
import io
import json
import sys
import zipfile
from copy import deepcopy
from pathlib import Path
from unittest.mock import patch

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / 'tools/docs'), str(ROOT / 'website')]

import lesson_release  # noqa: E402
import notebook_wheel  # noqa: E402
import promote  # noqa: E402

HEAD, TREE, STALE = 'a' * 40, 'b' * 40, 'c' * 40
HASH = 'd' * 64
APP = 'app-1440x900'
NOTEBOOK = 'notebook'
CONNECTED = 'app-connected'
LIVE = 'live-claude'
LESSON = 'lesson-1.1'
PRIVATE = 'https://storage.example/evidence/run-17'
HOSTED = 'https://github.com/enhantica/edi/actions/runs/19/artifacts/23'
EXPECTED = {
    APP: {LESSON},
    'app-1024x700': {LESSON},
    NOTEBOOK: {LESSON},
    'cli': {LESSON},
    CONNECTED: {'lesson-7.1', 'lesson-7.3'},
    LIVE: {LESSON},
    'live-outside-assistant': {LESSON},
}
ARTIFACT = {
    'id': 23,
    'name': 'lesson-replay-2',
    'expired': False,
    'workflow_run': {'id': 19},
    'digest': f'sha256:{HASH}',
    'size_in_bytes': 12000,
}
RUN = {
    'id': 19,
    'path': '.github/workflows/installers.yml',
    'head_branch': 'dev',
    'head_sha': HEAD,
    'head_repository': {'full_name': 'enhantica/edi'},
    'status': 'completed',
    'conclusion': 'success',
    'event': 'workflow_dispatch',
    'run_attempt': 2,
}
WHEEL = notebook_wheel.wheel_name('26.20.1')
WHEEL_RUN = {
    'commit': HEAD,
    'lesson_commit': HEAD,
    'mode': 'candidate-wheel',
    'version': '26.20.1',
    'wheel': WHEEL,
    'wheels': {WHEEL: HASH},
    'installer': {
        'run': 17,
        'attempt': 1,
        'artifact': 21,
        'sha256': HASH,
        'location': 'https://github.com/enhantica/edi/actions/runs/17/artifacts/21',
    },
    'lessons': [LESSON],
}


class TestReceipts:
    def setup_method(self) -> None:
        self.receipt = {'schema': 1, 'head': HEAD, 'tree': TREE, 'replays': {}, 'inspection': {}}
        self.witness = {}
        self.reports = {}
        self.run = RUN.copy()
        self.artifact = deepcopy(ARTIFACT)
        self.wheel = deepcopy(WHEEL_RUN)
        for route, names in EXPECTED.items():
            self.receipt['replays'][route] = {
                name: self._make_report(route, name, inspector=False) for name in sorted(names)
            }
        for kind in lesson_release.REPORTS:
            mark = self._make_report(f'inspection-{kind}', kind, inspector=True)
            self.receipt['inspection'][kind] = {**mark, 'round': 1}

    def _make_report(self, route: str, name: str, *, inspector: bool) -> dict:
        key = f'{route}-{name}'
        report, witness = f'{key}.md', f'{key}.json'
        location = HOSTED if route == 'cli' else PRIVATE
        result = 'Reference observation matched'
        lines = [
            f'Candidate: {HEAD}',
            f'Route: {route}',
            f'Source run: {location}',
            f'Witness: {witness}',
            f'Result for {name}: {result}',
        ]
        entry = {
            'status': 'pass',
            'result': result,
            'checks': {'reference value': {'expected': 1.25, 'observed': 1.26, 'tolerance': 0.02}},
        }
        data = {
            'candidate': HEAD,
            'tree': TREE,
            'route': route,
            'source': {'location': location, 'sha256': HASH, 'custodian': 'Documentation'},
            'entries': {name: entry},
        }
        if route == 'cli':
            data['source']['attempt'] = 2
        if route in lesson_release.APP_SIZES:
            data |= {'viewport': lesson_release.APP_SIZES[route], 'theme': 'light'}
            entry |= {'captured_cards': 8, 'completed': True}
            lines.append('Theme: light')
        if route == CONNECTED or route.startswith('live-'):
            data['mode'] = 'connected' if route == CONNECTED else 'live'
            outside = route == 'live-outside-assistant' or name == 'lesson-7.3'
            entry['provider'] = {
                'kind': 'outside' if outside else 'built-in',
                'name': 'Claude',
                'receipt': f'{PRIVATE}/provider',
            }
            if data['mode'] == 'live':
                lines.append('Mode: live')
        if route == NOTEBOOK:
            data['wheel_run'] = deepcopy(WHEEL_RUN)
        if inspector:
            data['round'] = 1
        self.witness[witness] = data
        self.reports[report] = lines
        return {'status': 'pass', 'result': result, 'evidence': report, 'witness': witness}

    def _read(self, path: str) -> str:
        if path == 'receipt.json':
            return json.dumps(self.receipt)
        if path.endswith('.json'):
            return json.dumps(self.witness[path])
        return '\n'.join(self.reports[path])

    def _source_api(self, endpoint: str) -> dict:
        return {'actions/runs/19/attempts/2': self.run, 'actions/artifacts/23': self.artifact}[
            endpoint
        ]

    def _validate(self) -> dict:
        return lesson_release.validate(
            self._read,
            HEAD,
            TREE,
            EXPECTED,
            wheel=self.wheel,
            app_counts={LESSON: 8},
            source_api=self._source_api,
        )

    def _route(self, route: str, name: str = LESSON) -> dict:
        return self.witness[f'{route}-{name}.json']

    def test_complete_source_witnesses(self) -> None:
        assert self._validate() == {route: len(names) for route, names in EXPECTED.items()}

    def test_matching_labels_without_source_run(self) -> None:
        del self._route(APP)['source']
        with pytest.raises(lesson_release.ReceiptError, match='source-run location'):
            self._validate()

    def test_report_must_display_the_source_link(self) -> None:
        self.reports[f'{APP}-{LESSON}.md'].remove(f'Source run: {PRIVATE}')
        with pytest.raises(lesson_release.ReceiptError, match='lacks candidate, route, source'):
            self._validate()

    def test_markdown_summary_cannot_witness_its_own_result(self) -> None:
        del self.receipt['replays'][APP][LESSON]['witness']
        with pytest.raises(lesson_release.ReceiptError, match='separate JSON witness'):
            self._validate()

    def test_sized_app_witness_must_have_every_card(self) -> None:
        self._route(APP)['entries'][LESSON]['captured_cards'] = 7
        with pytest.raises(lesson_release.ReceiptError, match='completed light-theme card'):
            self._validate()

    def test_notebook_rejects_stale_candidate_wheel(self) -> None:
        self.wheel['commit'] = STALE
        with pytest.raises(lesson_release.ReceiptError, match='different candidate'):
            self._validate()

    def test_notebook_rejects_incomplete_candidate_wheel_run(self) -> None:
        self.wheel['lessons'] = []
        with pytest.raises(lesson_release.ReceiptError, match='complete lesson roster'):
            self._validate()

    def test_notebook_rejects_false_installer_claim(self) -> None:
        self._route(NOTEBOOK)['wheel_run']['installer']['artifact'] = 999
        with pytest.raises(lesson_release.ReceiptError, match='differs from the installed'):
            self._validate()

    def test_cli_rejects_plausible_evidence_link_to_missing_run(self) -> None:
        self._route('cli')['source']['attempt'] = 3
        with pytest.raises(
            lesson_release.ReceiptError, match='could not read the GitHub source-run attempt'
        ):
            self._validate()

    def test_cli_rejects_plausible_evidence_link_to_other_head(self) -> None:
        self.run['head_sha'] = STALE
        with pytest.raises(lesson_release.ReceiptError, match='exact candidate'):
            self._validate()

    def test_cli_rejects_hosted_artifact_from_other_attempt(self) -> None:
        self.artifact['name'] = 'lesson-replay-1'
        with pytest.raises(lesson_release.ReceiptError, match='wrong run, attempt or digest'):
            self._validate()

    def test_cli_rejects_failed_result_even_with_pass_labels(self) -> None:
        self._route('cli')['entries'][LESSON]['checks']['reference value']['observed'] = 1.31
        with pytest.raises(lesson_release.ReceiptError, match='failed observed Result'):
            self._validate()

    def test_connected_rejects_a_missing_provider_receipt(self) -> None:
        self._route(CONNECTED, 'lesson-7.1')['entries']['lesson-7.1']['provider'].pop('receipt')
        with pytest.raises(lesson_release.ReceiptError, match='connected provider receipt'):
            self._validate()

    def test_connected_outside_project_requires_outside_provider_receipt(self) -> None:
        self._route(CONNECTED, 'lesson-7.3')['entries']['lesson-7.3']['provider']['kind'] = (
            'built-in'
        )
        with pytest.raises(lesson_release.ReceiptError, match='connected provider receipt'):
            self._validate()

    def test_live_route_rejects_a_recorded_exchange(self) -> None:
        self._route(LIVE)['mode'] = 'recorded'
        with pytest.raises(lesson_release.ReceiptError, match='live provider receipt'):
            self._validate()

    def test_restricted_run_needs_a_custodian(self) -> None:
        del self._route(LIVE)['source']['custodian']
        with pytest.raises(lesson_release.ReceiptError, match='evidence custodian'):
            self._validate()

    @pytest.mark.parametrize(
        ('route', 'lesson'), [(route, min(names)) for route, names in EXPECTED.items()]
    )
    def test_every_route_rejects_an_explicit_failure(self, route: str, lesson: str) -> None:
        self.receipt['replays'][route][lesson]['status'] = 'fail'
        with pytest.raises(lesson_release.ReceiptError, match='a passing result is required'):
            self._validate()

    def test_one_stale_witness_blocks_the_cohort(self) -> None:
        self._route(LIVE)['tree'] = STALE
        with pytest.raises(lesson_release.ReceiptError, match='wrong candidate, tree or route'):
            self._validate()


class TestInstaller:
    def setup_method(self) -> None:
        self.run = RUN.copy()
        self.artifact = {**ARTIFACT, 'name': 'installer-Linux-2'}
        self.job = {'name': 'installer · Linux', 'conclusion': 'success', 'head_sha': HEAD}

    def _api(self, _repo: str, endpoint: str) -> dict:
        return {
            'actions/runs/19': self.run,
            'actions/runs/19/attempts/2/jobs?per_page=100': {'jobs': [self.job], 'total_count': 1},
            'actions/runs/19/artifacts?per_page=100': {
                'artifacts': [self.artifact],
                'total_count': 1,
            },
        }[endpoint]

    def test_exact_installer_artifact(self) -> None:
        with patch.object(promote, 'api', self._api):
            proof, _ = notebook_wheel.installer_artifact(19, HEAD)
        assert (proof['run'], proof['attempt'], proof['artifact']) == (19, 2, 23)

    def test_wheel_refuses_installer_run_for_older_head(self) -> None:
        self.run['head_sha'] = STALE
        with (
            patch.object(promote, 'api', self._api),
            pytest.raises(ValueError, match='exact dev candidate'),
        ):
            notebook_wheel.installer_artifact(19, HEAD)

    def test_wheel_refuses_failed_installer_job(self) -> None:
        self.job['conclusion'] = 'failure'
        with (
            patch.object(promote, 'api', self._api),
            pytest.raises(ValueError, match='successful Linux installer job'),
        ):
            notebook_wheel.installer_artifact(19, HEAD)

    def test_wheel_refuses_artifact_with_no_digest(self) -> None:
        del self.artifact['digest']
        with (
            patch.object(promote, 'api', self._api),
            pytest.raises(ValueError, match='digest-verified archive'),
        ):
            notebook_wheel.installer_artifact(19, HEAD)

    @staticmethod
    def candidate_archive(installed: bytes) -> bytes:
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            proof = {
                'version': '26.20.1',
                'commit': HEAD,
                'platform': 'linux-x86_64',
                'wheel': WHEEL,
                'sha256': hashlib.sha256(b'qualified wheel bytes').hexdigest(),
                'passed': True,
            }
            archive.writestr('wheel-qualification.json', json.dumps(proof))
            archive.writestr(WHEEL, installed)
        return stream.getvalue()

    @pytest.mark.parametrize(
        ('contents', 'expected_error'),
        [
            (b'qualified wheel bytes', ''),
            (b'changed wheel bytes', 'Qualified Python wheel bytes differ'),
        ],
    )
    def test_candidate_archive_checks_internal_qualification(
        self, tmp_path: Path, contents: bytes, expected_error: str
    ) -> None:
        payload = self.candidate_archive(contents)
        self.artifact['digest'] = f'sha256:{hashlib.sha256(payload).hexdigest()}'

        def download(_command, stdout, **_kwargs):
            stdout.write(payload)

        with (
            patch.object(promote, 'api', self._api),
            patch.object(notebook_wheel, 'checkout', return_value=HEAD),
            patch.object(notebook_wheel.subprocess, 'run', download),
        ):
            if expected_error:
                with pytest.raises(ValueError, match=expected_error):
                    notebook_wheel.installer_wheel(19, tmp_path)
            else:
                proof, wheel = notebook_wheel.installer_wheel(19, tmp_path)
                assert wheel.read_bytes() == contents
                assert proof['installer']['sha256'] == hashlib.sha256(payload).hexdigest()
