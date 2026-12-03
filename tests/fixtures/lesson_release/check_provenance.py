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

import lesson_execution  # noqa: E402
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
HOSTED = 'https://github.com/enhantica/edi/actions/runs/19/attempts/2'
NOTEBOOK_ARTIFACT = 'https://github.com/enhantica/edi/actions/runs/19/artifacts/23'
CLI_LOG = b'2026-12-03T04:05:06.100Z lesson_cli: 1.1 ok (6/6 steps)\n'
NOTEBOOK_LOG = (
    b'2026-12-03T04:05:06.100Z ran /work/build/lessons/lesson-1.1.ipynb\n'
    + f'2026-12-03T04:05:07.100Z Lesson notebooks: candidate-wheel 26.20.1 at {HEAD}\n'.encode()
)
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


class ReceiptFixture:
    def setup_method(self) -> None:
        self.receipt = {'schema': 1, 'head': HEAD, 'tree': TREE, 'replays': {}, 'inspection': {}}
        self.witness = {}
        self.reports = {}
        self.run = {**RUN, 'path': '.github/workflows/ci.yml'}
        self.wheel = deepcopy(WHEEL_RUN)
        self.job = {
            'id': 42,
            'run_id': 19,
            'run_attempt': 2,
            'head_sha': HEAD,
            'name': 'test · Linux · 2/4',
            'status': 'completed',
            'conclusion': 'success',
            'steps': [
                {
                    'name': 'Run all CLI lessons and their declared result checks',
                    'conclusion': 'success',
                }
            ],
        }
        self.docs_job = {
            **self.job,
            'id': 43,
            'name': 'docs',
            'steps': [
                {
                    'name': 'Run the lessons with the installed candidate wheel',
                    'conclusion': 'success',
                }
            ],
        }
        self.cli_log = CLI_LOG
        self.notebook_log = NOTEBOOK_LOG
        self.archive = self._notebook_archive(WHEEL_RUN)
        self.artifact = {
            **ARTIFACT,
            'name': 'lesson-candidate-wheel-19-2',
            'digest': f'sha256:{hashlib.sha256(self.archive).hexdigest()}',
            'size_in_bytes': len(self.archive),
        }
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
        location = HOSTED if route in {'cli', NOTEBOOK} else PRIVATE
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
            data['source'] |= {'attempt': 2, 'sha256': hashlib.sha256(CLI_LOG).hexdigest()}
            entry['commands_run'] = [
                'step-01',
                'step-02',
                'step-03',
                'step-04',
                'step-05',
                'step-07',
            ]
            entry['outputs'] = {'step-07': 'same experiment file'}
        if route in lesson_release.APP_SIZES or route == CONNECTED or route.startswith('live-'):
            self._app_result(name, entry)
        if route.startswith('live-'):
            entry['result_interface'] = 'app'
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
            data['source'] |= {'attempt': 2, 'sha256': hashlib.sha256(NOTEBOOK_LOG).hexdigest()}
            data['wheel_run'] = deepcopy(WHEEL_RUN)
            entry['outputs'] = {'step-07': 'measured points: 3098\nsame measured data: True'}
        if inspector:
            data |= {'round': 1, 'release_blockers': [], 'unverified': []}
            lines.extend(['Release blockers: none', 'Unverified steps: none'])
        self.witness[witness] = data
        self.reports[report] = lines
        return {'status': 'pass', 'result': result, 'evidence': report, 'witness': witness}

    @staticmethod
    def _app_result(name: str, entry: dict) -> None:
        manual = {
            LESSON: 'Inspect the saved project and the stated values in the App.',
            'lesson-7.1': (
                'Use a recorded provider connection and inspect the connected '
                'and disconnected states.'
            ),
        }
        if name in manual:
            entry['manual_result'] = {
                'criterion': manual[name],
                'observation': 'The route showed the required state.',
            }
        else:
            entry['checkpoints'] = lesson_release.app_checkpoint_lines('7.3', ['step-07'])
            entry['outputs'] = {
                'step-07': (
                    'same saved fit success\n'
                    'same current Free and Shared flags\n'
                    'same measured data'
                )
            }

    @staticmethod
    def _notebook_archive(wheel: dict) -> bytes:
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            archive.writestr('wheel-run.json', json.dumps(wheel))
        return stream.getvalue()

    def _notebook_hosted(self, location: str, digest: str) -> None:
        self.reports[f'{NOTEBOOK}-{LESSON}.md'].remove(f'Source run: {HOSTED}')
        self.reports[f'{NOTEBOOK}-{LESSON}.md'].append(f'Source run: {location}')
        self._route(NOTEBOOK)['source'] = {'location': location, 'attempt': 2, 'sha256': digest}

    def _read(self, path: str) -> str:
        if path == 'receipt.json':
            return json.dumps(self.receipt)
        if path.endswith('.json'):
            return json.dumps(self.witness[path])
        return '\n'.join(self.reports[path])

    def _source_api(self, endpoint: str) -> dict | bytes:
        return {
            'actions/runs/19/attempts/2': self.run,
            'actions/runs/19/attempts/2/jobs?per_page=100': {
                'jobs': [self.job, self.docs_job],
                'total_count': 2,
            },
            'actions/jobs/42/logs': self.cli_log,
            'actions/jobs/43/logs': self.notebook_log,
            'actions/artifacts/23': self.artifact,
            'actions/artifacts/23/zip': self.archive,
        }[endpoint]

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


class TestReceiptShape(ReceiptFixture):
    def test_complete_source_witnesses(self) -> None:
        assert self._validate() == {route: len(names) for route, names in EXPECTED.items()}

    @pytest.mark.parametrize('field', ['release_blockers', 'unverified'])
    def test_round_limit_cannot_replace_required_inspection(self, field: str) -> None:
        mark = self.receipt['inspection']['application']
        witness = self._route('inspection-application', 'application')
        mark |= {'round': 3, 'status': 'filed', 'issues': ['edi#100']}
        witness['round'] = 3
        witness['entries']['application']['status'] = 'filed'
        self.reports[mark['evidence']].append('Nonblocking follow-up: edi#100')
        assert self._validate() == {route: len(names) for route, names in EXPECTED.items()}
        del witness[field]
        with pytest.raises(lesson_release.ReceiptError, match='blocking and unverified findings'):
            self._validate()
        witness[field] = ['The candidate did not establish the requested result']
        with pytest.raises(lesson_release.ReceiptError, match='blocking and unverified findings'):
            self._validate()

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

    @pytest.mark.parametrize(
        ('route', 'lesson'), [(route, min(names)) for route, names in EXPECTED.items()]
    )
    @pytest.mark.parametrize(
        ('defect', 'message'),
        [
            ('failed', 'a passing result is required'),
            ('missing', 'source-run location'),
            ('stale', 'wrong candidate, tree or route'),
        ],
    )
    def test_every_route_refuses_failed_missing_or_stale_evidence(
        self, route: str, lesson: str, defect: str, message: str
    ) -> None:
        if defect == 'failed':
            self.receipt['replays'][route][lesson]['status'] = 'fail'
        elif defect == 'missing':
            del self._route(route, lesson)['source']
        else:
            self._route(route, lesson)['tree'] = STALE
        with pytest.raises(lesson_release.ReceiptError, match=message):
            self._validate()

    @pytest.mark.parametrize('route', ['cli', NOTEBOOK])
    def test_public_routes_require_a_hosted_tests_source(self, route: str) -> None:
        self._route(route)['source'] = {
            'location': PRIVATE,
            'sha256': HASH,
            'custodian': 'Documentation',
        }
        with pytest.raises(lesson_release.ReceiptError, match='requires a hosted Tests source'):
            self._validate()


class TestHostedResults(ReceiptFixture):
    def test_cli_reads_a_color_framed_success_line(self) -> None:
        self.cli_log = b'2026-12-03T04:05:06.100Z \x1b[32mlesson_cli: 1.1 ok (6/6 steps)\x1b[0m\n'
        self._route('cli')['source']['sha256'] = hashlib.sha256(self.cli_log).hexdigest()
        assert self._validate()['cli'] == 1

    def test_cli_rejects_plausible_evidence_link_to_missing_run(self) -> None:
        self._route('cli')['source'] |= {'attempt': 3, 'location': HOSTED[:-1] + '3'}
        with pytest.raises(
            lesson_release.ReceiptError, match='could not read the GitHub source-run attempt'
        ):
            self._validate()

    def test_cli_rejects_plausible_evidence_link_to_other_head(self) -> None:
        self.run['head_sha'] = STALE
        with pytest.raises(lesson_release.ReceiptError, match='exact candidate'):
            self._validate()

    @pytest.mark.parametrize(
        ('defect', 'message'),
        [
            ('workflow', 'Tests workflow'),
            ('step', 'unique successful lesson step'),
            ('job', 'unique successful lesson step'),
            ('job-head', 'lesson job did not succeed on the exact candidate'),
            ('job-attempt', 'lesson job did not succeed on the exact candidate'),
            ('job-run', 'lesson job did not succeed on the exact candidate'),
            ('asserted-result', 'hosted job did not report this lesson passing'),
            ('digest', 'hosted lesson log digest differs'),
        ],
    )
    def test_cli_requires_the_hosted_lesson_runner(self, defect: str, message: str) -> None:
        if defect == 'workflow':
            self.run['path'] = '.github/workflows/installers.yml'
        elif defect == 'step':
            self.job['steps'][0]['conclusion'] = 'skipped'
        elif defect == 'job':
            self.job['name'] = 'report · Linux'
        elif defect == 'job-head':
            self.job['head_sha'] = STALE
        elif defect == 'job-attempt':
            self.job['run_attempt'] = 1
        elif defect == 'job-run':
            self.job['run_id'] = 18
        elif defect == 'asserted-result':
            self.cli_log = CLI_LOG.replace(b'(6/6 steps)', b'(5/5 steps)')
            self._route('cli')['source']['sha256'] = hashlib.sha256(self.cli_log).hexdigest()
        else:
            self._route('cli')['source']['sha256'] = HASH
        with pytest.raises(lesson_release.ReceiptError, match=message):
            self._validate()

    @pytest.mark.parametrize('route', ['cli', NOTEBOOK])
    def test_expected_equals_observed_does_not_replace_authored_output(self, route: str) -> None:
        entry = self._route(route)['entries'][LESSON]
        del entry['outputs']
        with pytest.raises(
            lesson_release.ReceiptError, match='missing authored Result step output'
        ):
            self._validate()

    @pytest.mark.parametrize('route', ['cli', NOTEBOOK])
    def test_authored_result_value_must_match(self, route: str) -> None:
        self._route(route)['entries'][LESSON]['outputs']['step-07'] = 'arbitrary output'
        with pytest.raises(ValueError, match='Result did not match'):
            self._validate()

    def test_cli_cannot_omit_an_authored_command(self) -> None:
        self._route('cli')['entries'][LESSON]['commands_run'].pop()
        with pytest.raises(lesson_release.ReceiptError, match='commands differ'):
            self._validate()

    @pytest.mark.parametrize(
        'output',
        [
            None,
            'arbitrary output',
            '3000 points, tallest point at 38.95 degrees, intensity 4134.25',
        ],
    )
    @staticmethod
    def test_saved_verifier_requires_expected_stdout_even_at_exit_zero(output) -> None:
        commands = lesson_execution.declarations()['2.1']['cli']['commands']
        entry = {'commands_run': commands, 'saved_result_exit': 0}
        if output is not None:
            entry['saved_result_output'] = output
        with pytest.raises(ValueError, match='saved Result did not match'):
            lesson_release.declared_result('cli', 'lesson-2.1', entry)

    @staticmethod
    def test_saved_verifier_accepts_declared_stdout() -> None:
        commands = lesson_execution.declarations()['2.1']['cli']['commands']
        entry = {
            'commands_run': commands,
            'saved_result_exit': 0,
            'saved_result_output': (
                '3001 points, tallest point at 38.95 degrees, intensity 4134.25'
            ),
        }
        assert lesson_release.declared_result('cli', 'lesson-2.1', entry) == len(commands)

    def test_fast_workflow_cannot_replace_the_sized_app_capture(self) -> None:
        self._route(APP)['source'] |= {'location': HOSTED, 'attempt': 2}
        with pytest.raises(lesson_release.ReceiptError, match='approved storage'):
            self._validate()

    def test_app_cannot_skip_a_typed_checkpoint(self) -> None:
        self._route(CONNECTED, 'lesson-7.3')['entries']['lesson-7.3']['checkpoints'] = {}
        with pytest.raises(lesson_release.ReceiptError, match='authored App Result checkpoints'):
            self._validate()

    def test_outside_app_checkpoint_cannot_replace_the_opened_project_verifier(self) -> None:
        entry = self._route(CONNECTED, 'lesson-7.3')['entries']['lesson-7.3']
        entry['outputs'] = {'step-07': 'same saved fit success'}
        with pytest.raises(ValueError, match=r'7\.3 app step-07: Result did not match'):
            self._validate()

    def test_live_cannot_replace_the_manual_result_criterion(self) -> None:
        self._route(LIVE)['entries'][LESSON]['manual_result']['criterion'] = 'Any task completed'
        with pytest.raises(lesson_release.ReceiptError, match='manual Result'):
            self._validate()

    @pytest.mark.parametrize('source', ['logs', 'artifact'])
    def test_hosted_notebook_records_the_qualified_wheel(self, source: str) -> None:
        if source == 'artifact':
            self._notebook_hosted(
                NOTEBOOK_ARTIFACT, self.artifact['digest'].removeprefix('sha256:')
            )
        else:
            self._notebook_hosted(HOSTED, hashlib.sha256(self.notebook_log).hexdigest())
        assert self._validate()[NOTEBOOK] == 1

    @pytest.mark.parametrize(
        ('defect', 'message'),
        [
            ('artifact-name', 'source artifact has the wrong run, attempt or digest'),
            ('different-summary', 'hosted wheel summary differs from executed lessons'),
            ('changed-bytes', 'hosted wheel summary archive digest differs'),
            ('step', 'unique successful lesson step'),
        ],
    )
    def test_notebook_refuses_false_hosted_qualification(self, defect: str, message: str) -> None:
        if defect == 'artifact-name':
            self.artifact['name'] = 'lesson-candidate-wheel-19-1'
        elif defect == 'different-summary':
            self.archive = self._notebook_archive({**WHEEL_RUN, 'version': '26.19'})
            self.artifact['digest'] = f'sha256:{hashlib.sha256(self.archive).hexdigest()}'
            self.artifact['size_in_bytes'] = len(self.archive)
        elif defect == 'changed-bytes':
            self.archive = b'arbitrary data'
        else:
            self.docs_job['steps'][0]['name'] = 'Run the lesson notebooks'
        self._notebook_hosted(NOTEBOOK_ARTIFACT, self.artifact['digest'].removeprefix('sha256:'))
        with pytest.raises(lesson_release.ReceiptError, match=message):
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
