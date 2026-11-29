# SPDX-License-Identifier: BSD-3-Clause
"""Maintenance tool rollback with independent release bytes and local payloads."""

import hashlib
import importlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tools.installer import package

ROOT = Path(__file__).resolve().parents[3]
WINDOWS_JOURNEY = ROOT / 'tests/fixtures/maintenance_update/windows_rollback.mjs'
WINDOWS_STAGED = 'MaintenanceTool.update.exe'
WINDOWS_VERIFIED = 'MaintenanceTool.verified-1234567890000.exe'
WINDOWS_RECORD = 'MaintenanceTool.expected'
WINDOWS_REMOVED = 'MaintenanceTool.exe.removed'
WINDOWS_HANDOFF_FILES = (
    WINDOWS_STAGED,
    'MaintenanceTool.verified.part',
    WINDOWS_VERIFIED,
    'MaintenanceTool.verified-2.exe',
    'MaintenanceTool.exe.repair',
    'MaintenanceTool.expected.part',
    WINDOWS_REMOVED,
)
WINDOWS_FINAL_WRITE_FILES = ('MaintenanceTool.exe.new', 'MaintenanceTool.exe.tmp.abc.1')
RELEASES = {
    'offline': b'original maintenance executable',
    'online': b'installed maintenance executable',
    'failing-26.18': b'new maintenance executable from the failed update',
}
RELEASE_DIGESTS = {name: hashlib.sha256(content).hexdigest() for name, content in RELEASES.items()}
WINDOWS_PRIOR_RECOVERY = f'MaintenanceTool.recovery-{RELEASE_DIGESTS["online"]}.exe'
WINDOWS_NEW_RECOVERY = f'MaintenanceTool.recovery-{RELEASE_DIGESTS["failing-26.18"]}.exe'
WINDOWS_RECOVERY_INPUTS = (WINDOWS_RECORD, *WINDOWS_FINAL_WRITE_FILES, WINDOWS_PRIOR_RECOVERY)
APP = Path('bin/EasyDiffraction')
RUNTIME = Path('installer-runtime')
LIBRARY = RUNTIME / 'lib/libQt6Core.so.6'
REGISTER_OPERATIONS = """
const fs = require('node:fs');
const vm = require('node:vm');
const operations = [];
const installer = {
    isInstaller: () => true,
    isUpdater: () => false,
    installationFinished: {connect() {}}
};
const component = {createOperations() {}, addOperation: (...args) => operations.push(args)};
const scope = {installer, component, systemInfo: {kernelType: 'linux'}};
vm.runInNewContext(fs.readFileSync(process.argv[1], 'utf8'), scope);
new scope.Component().createOperations();
process.stdout.write(JSON.stringify(operations));
"""

# QtIFW 4.11.0 packagemanagercore_p.cpp, runPackageUpdater: installationStarted,
# beginInstallation, undo old Extract, unpack all new archives, rollback, installationFinished.
LEGACY_UPDATE = """
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {spawnSync} = require('node:child_process');
const [target, oldApp, packages, appMarker, appId, toolId] = process.argv.slice(1);
function signal() {
    const listeners = [];
    return {
        connect(owner, slot) {
            listeners.push(slot ? slot.bind(owner) : owner);
        },
        emit() { for (const slot of listeners) slot(); }
    };
}
const QInstaller = {Success: 0, Failure: 1, Running: 2, Canceled: 3};
const components = {};
let admin = true;
const installer = {
    status: QInstaller.Running,
    installationStarted: signal(),
    installationFinished: signal(),
    isUpdater: () => true,
    isInstaller: () => false,
    isPackageManager: () => false,
    isMaintainer: () => true,
    hasAdminRights: () => admin,
    gainAdminRights() { admin = true; return true; },
    dropAdminRights() { admin = false; },
    value: key => ({TargetDir: target, os: 'x11'})[key] ?? '',
    componentByName: name => components[name],
    fileExists: file => fs.existsSync(file),
    interrupt() { this.status = QInstaller.Canceled; },
    execute(program, args) {
        if (!admin)
            return ['', 1];
        const expand = value => value.replaceAll('@TargetDir@', target);
        const ran = spawnSync(expand(program), args.map(expand), {
            stdio: ['ignore', 'pipe', 'pipe'], encoding: 'utf8'
        });
        if (ran.error)
            throw new Error(`Could not launch ${program}: ${ran.error.code}`);
        if (ran.status !== 0)
            process.stderr.write(ran.stderr);
        return [ran.stdout, ran.status];
    }
};
function loadComponent(id, name) {
    const folder = path.join(packages, id);
    const script = path.join(folder, 'meta', name);
    if (!fs.existsSync(script))
        return null;
    const installed = id === appId;
    const component = {
        installed,
        isInstalled: () => installed,
        updateRequested: () => installed,
        installationRequested: () => !installed,
        installedVersion: installed ? '2026.11.27' : '',
        beginInstallation() {}
    };
    components[id] = component;
    const scope = {installer, component, QInstaller, systemInfo: {kernelType: 'linux'}};
    vm.runInNewContext(fs.readFileSync(script, 'utf8'), scope);
    return {callbacks: new scope.Component(), payload: path.join(folder, 'data')};
}
function undoExtract(source, destination) {
    for (const entry of fs.readdirSync(source, {withFileTypes: true})) {
        const from = path.join(source, entry.name);
        const to = path.join(destination, entry.name);
        if (!entry.isDirectory()) {
            fs.rmSync(to, {force: true});
            continue;
        }
        undoExtract(from, to);
        try { fs.rmdirSync(to); }
        catch (error) { if (!['ENOENT', 'ENOTEMPTY'].includes(error.code)) throw error; }
    }
}
const selected = [
    loadComponent(appId, 'installscript.qs'),
    loadComponent(toolId, 'maintenancescript.qs')
].filter(Boolean);
installer.installationStarted.emit();
for (const {callbacks} of selected)
    callbacks.beginInstallation?.();
if (installer.status !== QInstaller.Running)
    throw new Error('The update stopped before the injected failure');
const library = 'lib/libQt6Core.so.6';
const runtime = path.join(target, 'installer-runtime', library);
const backup = path.join(target, 'installer-runtime.old', library);
if (!fs.existsSync(backup) || !fs.readFileSync(backup).equals(fs.readFileSync(runtime))
    || !fs.existsSync(path.join(target, 'installer-runtime.old-token')))
    throw new Error('The updater must keep the released runtime before undoing its extraction');
if (!fs.existsSync(path.join(target, 'maintenance-update', '.claim')))
    throw new Error('The updater must claim staging before unpacking');
undoExtract(oldApp, target);
for (const {payload} of selected)
    fs.cpSync(payload, target, {recursive: true});
const extracted = fs.readFileSync(path.join(target, appMarker), 'utf8');
if (fs.existsSync(runtime))
    throw new Error('The released extraction must have removed the runtime before the failure');
for (const {payload} of [...selected].reverse())
    undoExtract(payload, target);
installer.status = QInstaller.Failure;
// IFW drops the rights it gained for the protected installation before the completion signal.
admin = false;
installer.installationFinished.emit();
if (admin)
    throw new Error('The rollback completion handlers must release the update rights');
process.stdout.write(extracted);
"""


@pytest.fixture
def windows_protocol(monkeypatch):
    monkeypatch.syspath_prepend(str(ROOT / 'tools/installer'))
    protocol = importlib.import_module('protocol_check')
    monkeypatch.setattr(protocol, 'SYSTEM', 'windows')
    monkeypatch.setattr(importlib.import_module('package'), 'SYSTEM', 'windows')
    monkeypatch.delenv('EDI_CODESIGN', raising=False)
    monkeypatch.setattr(protocol, 'maintenance_pages', lambda *_args, **_kwargs: None)
    monkeypatch.setattr(protocol, 'nothing_offered', lambda *_args: None)
    return protocol


@pytest.fixture
def windows_handoff(tmp_path, windows_protocol):
    target = tmp_path / 'Program Files' / 'EasyDiffraction'
    target.mkdir(parents=True)
    installed = target / 'MaintenanceTool.exe'
    installed.write_bytes(RELEASES['online'])
    components = target / 'components.xml'
    components.write_text('<Components/>', encoding='utf-8')
    incoming = tmp_path / WINDOWS_STAGED
    incoming.write_bytes(RELEASES['failing-26.18'])
    unrelated = target / 'UserData.txt'
    unrelated.write_bytes(b'preserve user files')
    other_run = tmp_path / 'temp' / 'EasyDiffraction-MaintenanceTool-100-100'
    other_run.mkdir(parents=True)
    (other_run / WINDOWS_STAGED).write_bytes(b'another run')
    evidence = tmp_path / windows_protocol.FAILURE_EVIDENCE_NAME
    script = tmp_path / 'maintenancescript.qs'

    def run(**scenario):
        if scenario.get('mode') == 'install':
            installed.unlink()
            components.unlink()
        text = (
            windows_protocol.failing_tool_script(evidence, APP)
            if scenario.get('failure') == 'receipt'
            else package.maintenance_script()
        )
        script.write_text(text, encoding='utf-8')
        package.write_staged_tool_digest(script, hashlib.sha256(incoming.read_bytes()).hexdigest())
        result = subprocess.run(
            [
                'node',
                WINDOWS_JOURNEY,
                script,
                ROOT / 'tools/installer/Installer.qs',
                target,
                incoming,
                evidence,
                json.dumps(scenario),
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=4,
        )
        assert result.returncode == 0, (
            'The updater must reach the selected transition in the handoff table: ' + result.stderr
        )
        assert unrelated.read_bytes() == b'preserve user files', (
            'The handoff may retire owned artifacts and must preserve unrelated installation files'
        )
        assert (other_run / WINDOWS_STAGED).read_bytes() == b'another run', (
            'Modern updates leave other runs in the temporary directory untouched'
        )
        return json.loads(result.stdout)

    return target, installed, evidence, run


def test_windows_start_retires_old_staging_by_name_before_unpack(windows_handoff):
    target, installed, _evidence, run = windows_handoff
    for name in WINDOWS_HANDOFF_FILES:
        (target / name).write_bytes(b'interrupted staging')
    record = target / WINDOWS_RECORD
    original_record = f'{RELEASE_DIGESTS["online"]}\nnone\n'.encode('ascii')
    record.write_bytes(original_record)
    held_rename = 'MaintenanceTool.exe.new'
    (target / held_rename).write_bytes(RELEASES['online'])
    result = run(mode='update', protection='internal', failure='before-check', held=[held_rename])
    assert result['status'] == 'canceled-before-check', (
        'An old final-write file may remain held while the new update reaches unpacking'
    )
    assert not set(WINDOWS_HANDOFF_FILES).intersection(result['beforeUnpack']), (
        'Startup retires all other handoff artifacts before extracting new bytes'
    )
    assert record.name in result['beforeUnpack'] and record.read_bytes() == original_record, (
        'Startup and early cancellation preserve the committed recovery record'
    )
    assert (target / held_rename).read_bytes() == RELEASES['online'], (
        'Startup and cancel leave a previous final-write candidate intact'
    )
    assert installed.read_bytes() == RELEASES['online'], (
        'Startup retirement leaves the signed tool intact'
    )


@pytest.mark.parametrize(
    ('failure', 'outcome'),
    [
        ('before-check', 'canceled-before-check'),
        ('receipt', 'canceled-after-check'),
        ('unpack', 'canceled-unpack'),
        ('missing', 'canceled-verification'),
        ('partial', 'canceled-verification'),
        ('corrupt-copy', 'canceled-verification'),
    ],
)
def test_windows_rollback_cleans_the_run_handoff_at_both_failure_points(
    windows_handoff, windows_protocol, failure, outcome
):
    target, installed, evidence, run = windows_handoff
    result = run(mode='update', protection='internal', failure=failure, removedAtCancel=True)
    assert result['status'] == outcome, 'The run must reach the selected Windows failure point'
    assert not result['replacement'], 'Rollback leaves no published replacement for IFW to consume'
    assert installed.read_bytes() == RELEASES['online'], (
        'Rollback preserves the previously installed Windows Maintenance Tool bytes'
    )
    assert result['grants'] >= 1, (
        'Rollback settles the installation files after IFW drops internally acquired rights'
    )
    assert not any((target / name).exists() for name in WINDOWS_HANDOFF_FILES) and not list(
        target.glob('MaintenanceTool.verified*.exe')
    ), 'Windows rollback retires the files owned by the interrupted handoff'
    if failure == 'receipt':
        found = windows_protocol.failure_evidence(evidence, target)
        candidate = Path(result['registered'][0]).name
        expected = (candidate, RELEASE_DIGESTS['failing-26.18'])
        assert result['receiptFile'] == candidate and found['published'] == expected, (
            'The native failure receipt hashes the verified candidate after it is registered'
        )
    else:
        assert not evidence.exists(), 'An earlier failure never emits the late handoff receipt'


@pytest.mark.parametrize('failure', ['held-rollback', 'receipt'])
def test_windows_held_rollback_stops_reuse_until_retirement_can_finish(windows_handoff, failure):
    target, installed, _evidence, run = windows_handoff
    is_late = failure == 'receipt'
    stopped = run(mode='update', protection='internal', failure=failure, holdAtReceipt=is_late)
    held = target / (stopped['receiptFile'] if is_late else WINDOWS_STAGED)
    outcome = 'canceled-after-check' if is_late else 'canceled-before-check'
    assert stopped['status'] == outcome and held.is_file(), (
        'A held handoff artifact survives cancel and stays in the installation for a later retry'
    )
    before = held.read_bytes()
    blocked = run(mode='update', protection='internal', failure='blocked-start', held=[held.name])
    assert blocked['status'] == 'blocked-start' and held.read_bytes() == before, (
        'A later update stops before unpacking when an owned staging file cannot be retired'
    )
    resumed = run(mode='update', protection='internal', failure='before-check')
    assert resumed['status'] == 'canceled-before-check' and not held.exists(), (
        'Once released, the next update can retire the old file before using the staging path'
    )
    assert installed.read_bytes() == RELEASES['online'], (
        'Both blocked and retried operations preserve the signed tool already installed'
    )


@pytest.mark.parametrize(
    ('fallback', 'repair', 'protection', 'message'),
    [
        (False, None, 'internal', None),
        (True, None, 'internal', None),
        (True, None, 'already-elevated', None),
        (True, 'bad', 'internal', 'maintenanceToolNotInstalled'),
    ],
    ids=['fresh-install', 'fallback-elevated', 'fallback-already-elevated', 'failed-repair'],
)
def test_windows_fresh_install_repair_publishes_only_verified_bytes(
    windows_handoff, fallback, repair, protection, message
):
    target, installed, _evidence, run = windows_handoff
    result = run(mode='install', fallback=fallback, repair=repair, protection=protection)
    assert result['status'] == 'finished', 'Fresh-install qualification reaches its finish handler'
    assert result['grants'] == (protection == 'internal'), (
        'Fresh-install repair reacquires internally granted rights and reuses existing elevation'
    )
    expected = b'framework fallback' if message else RELEASES['failing-26.18']
    assert installed.read_bytes() == expected, (
        'Fresh-install repair publishes verified bytes or preserves the prior destination'
    )
    assert result['warnings'] == ([message] if message else []), (
        'Fresh-install repair reports a failed handoff and remains quiet on verified success'
    )
    expected_record = f'{RELEASE_DIGESTS["failing-26.18"]}\nnone\n'
    assert result['recordAtCommit'] == expected_record, (
        'The fresh installer records the verified tool before IFW commits'
    )
    assert (target / WINDOWS_RECORD).read_text(encoding='ascii') == expected_record, (
        'Post-commit repair leaves the original verified record in place'
    )
    assert not any((target / name).exists() for name in WINDOWS_HANDOFF_FILES), (
        'Fresh-install completion retires unpacked, verified and repair files'
    )


def test_windows_cancelled_fresh_install_removes_its_record(windows_handoff):
    target, installed, _evidence, run = windows_handoff
    result = run(mode='install', protection='internal', failure='after-check')
    assert result['status'] == 'canceled-after-check' and result['recordAtCommit'], (
        'The fixture cancels a fresh installation after its verification publishes a record'
    )
    assert not (target / WINDOWS_RECORD).exists() and not installed.exists(), (
        'Cancellation leaves neither the new installation record nor its executable'
    )


@pytest.mark.parametrize(
    ('retry', 'occupied', 'message'),
    [
        (None, False, None),
        ('missing', False, None),
        ('valid', True, None),
        ('failed', True, 'maintenanceToolNotUpdated'),
        ('bad', True, 'maintenanceToolNotUpdated'),
    ],
    ids=[
        'verified-update',
        'retry-missing',
        'retry-occupied',
        'retry-extract-failed',
        'retry-bad-bytes',
    ],
)
def test_windows_update_hands_ifw_only_the_verified_registered_copy(
    windows_handoff, retry, occupied, message
):
    target, installed, _evidence, run = windows_handoff
    previous = seed_windows_recovery(target)
    result = run(
        mode='update',
        protection='internal',
        retry=retry,
        occupiedRetry=occupied,
        holdRejected=occupied,
    )
    assert result['status'] == 'finished' and result['grants'] == 1, (
        'The updater reaches the successful finish handler and regains the run rights'
    )
    registrations = [Path(path) for path in result['registered']]
    candidate = registrations[-1]
    initial = registrations[0]
    if retry is None:
        assert registrations == [initial], 'A valid initial registration stays in place'
    else:
        assert registrations[:2] == [
            initial,
            target / 'MaintenanceTool.exe/none',
        ], 'The rejected registration is replaced by a path where no file can exist'
        if message:
            assert registrations[1:] == [installed / 'none'] * (len(registrations) - 1), (
                'After a failed retry, IFW never regains a consumable registration'
            )
        else:
            assert len(registrations) == 3, (
                'A successful retry registers its verified candidate once'
            )
            assert candidate.parent == target and re.fullmatch(
                r'MaintenanceTool\.verified-\d+-\d+\.exe', candidate.name
            ), 'Each successful retry registers a fresh verified destination in the installation'
    assert result['performedExtracts'] == (retry is not None), (
        'Only a missing or rejected verified copy causes a second extraction'
    )
    assert candidate.exists() is (message is None), (
        'An unsuccessful retry leaves the registered destination absent'
    )
    if occupied:
        assert initial.read_bytes() == b'rejected replacement', (
            'A held rejected copy stays on disk outside the registered destination'
        )
        collision = target / 'MaintenanceTool.verified-2-123456789.exe'
        assert (
            candidate != collision and collision.read_bytes() == b'occupied retry destination'
        ), 'An occupied retry destination is preserved outside the registration'
    if message is None:
        assert candidate.read_bytes() == RELEASES['failing-26.18'], (
            'The file left for IFW contains the verified release bytes'
        )
    if retry == 'bad':
        assert not (target / WINDOWS_NEW_RECOVERY).exists(), (
            'An unpacked tool with the wrong digest cannot become the recovery copy'
        )
        assert {name: (target / name).read_bytes() for name in previous} == previous, (
            'Without a viable candidate or recovery copy, every previous recovery input stays'
        )
    else:
        assert (target / WINDOWS_NEW_RECOVERY).read_bytes() == RELEASES['failing-26.18'], (
            'The app can recover from a failed final write using the digest-named copy'
        )
        expected = [RELEASE_DIGESTS[key] for key in ('failing-26.18', 'online')]
        assert (target / WINDOWS_RECORD).read_text(encoding='ascii').splitlines() == expected, (
            'With a viable recovery copy the new record names both generations'
        )
    assert not (target / WINDOWS_STAGED).exists(), (
        'Completion settles the unpacked source after publishing the recovery inputs'
    )
    warnings = [message] if message else []
    # Retry and recovery placement can each report their own failure.
    assert result['warnings'] == warnings or (
        retry == 'bad' and result['warnings'] == warnings * 2
    ), 'The updater reports a failed retry and stays quiet when handoff is ready'
    assert not (target / 'MaintenanceTool.expected.part').exists(), (
        'The atomic move consumes the written partial record'
    )
    assert installed.read_bytes() == RELEASES['online'], (
        'The old signed tool remains in place until IFW performs its final write and rename'
    )


def test_windows_failed_final_write_leaves_old_tool_and_repair_record(windows_handoff):
    target, installed, _evidence, run = windows_handoff
    seed_windows_recovery(target)
    result = run(mode='update', protection='internal', finalWriteFailed=True)
    expected = [
        hashlib.sha256(RELEASES[release]).hexdigest() for release in ('failing-26.18', 'online')
    ]
    assert not result['replacement'] and installed.read_bytes() == RELEASES['online'], (
        'A failed final write removes the verified input and preserves the previous signed tool'
    )
    assert (target / WINDOWS_RECORD).read_text(encoding='ascii').splitlines() == expected, (
        'The finish handler leaves the exact new and previous digests for app recovery'
    )
    assert (target / WINDOWS_NEW_RECOVERY).read_bytes() == RELEASES['failing-26.18'], (
        'The app retains the signed recovery bytes after the final write fails'
    )


def test_windows_verified_replacement_alone_cannot_publish_a_record(windows_handoff):
    target, installed, _evidence, run = windows_handoff
    previous = seed_windows_recovery(target)
    result = run(mode='update', protection='internal', held=[WINDOWS_NEW_RECOVERY])
    initial, candidate = map(Path, result['registered'])
    assert initial.read_bytes() == RELEASES['failing-26.18'] and candidate == installed / 'none', (
        'A verified B cannot be handed off without a usable recovery copy'
    )
    assert result['warnings'] == ['maintenanceToolNotUpdated'], (
        'A missing recovery copy produces an update warning'
    )
    assert {name: (target / name).read_bytes() for name in previous} == previous, (
        'The failed publication preserves all previously committed recovery inputs'
    )


def seed_windows_recovery(target):
    recorded = f'{RELEASE_DIGESTS["online"]}\n{RELEASE_DIGESTS["offline"]}\n'.encode()
    state = {
        WINDOWS_RECORD: recorded,
        WINDOWS_PRIOR_RECOVERY: RELEASES['online'],
        WINDOWS_FINAL_WRITE_FILES[0]: RELEASES['online'],
        WINDOWS_FINAL_WRITE_FILES[1]: RELEASES['offline'],
    }
    for name, content in state.items():
        (target / name).write_bytes(content)
    return state


@pytest.mark.parametrize('blocked', [False, True], ids=['record-published', 'record-held'])
def test_windows_update_retires_previous_recovery_only_after_record_publication(
    windows_handoff, blocked
):
    target, installed, _evidence, run = windows_handoff
    previous = seed_windows_recovery(target)
    result = run(mode='update', protection='internal', held=[WINDOWS_RECORD] if blocked else [])
    assert result['status'] == 'finished' and installed.read_bytes() == RELEASES['online'], (
        'The finish handler runs while the current signed executable is still installed'
    )
    assert (target / WINDOWS_NEW_RECOVERY).read_bytes() == RELEASES['failing-26.18'], (
        'The new copy has its own digest-named destination'
    )
    if blocked:
        assert {name: (target / name).read_bytes() for name in previous} == previous, (
            'A failed record publication keeps every previously committed recovery input'
        )
        assert Path(result['registered'][-1]) == installed / 'none' and result['warnings'] == [
            'maintenanceToolNotRecorded'
        ], 'Failed record publication withdraws the replacement and tells the user'
    else:
        assert not any((target / name).exists() for name in previous if name != WINDOWS_RECORD), (
            'Publishing the new record allows retirement of the previous recovery artifacts'
        )
        assert (target / WINDOWS_RECORD).read_text(encoding='ascii').splitlines() == [
            RELEASE_DIGESTS['failing-26.18'],
            RELEASE_DIGESTS['online'],
        ], 'The new record names the new and previous signed tools'


@pytest.mark.parametrize('failure', ['before-check', 'receipt'])
def test_windows_failed_update_preserves_the_committed_recovery_record(windows_handoff, failure):
    target, installed, _evidence, run = windows_handoff
    previous = seed_windows_recovery(target)
    result = run(mode='update', protection='internal', failure=failure)
    outcome = 'canceled-after-check' if failure == 'receipt' else 'canceled-before-check'
    assert result['status'] == outcome, 'The update reaches the selected failure point'
    assert result['recordAtCommit'].encode('ascii') == previous[WINDOWS_RECORD], (
        'A recorded update leaves the previous record in place throughout rollback'
    )
    assert {name: (target / name).read_bytes() for name in previous} == previous, (
        'The failed handoff preserves the prior record and every recovery candidate byte for byte'
    )
    assert not any((target / name).exists() for name in WINDOWS_HANDOFF_FILES) and not list(
        target.glob('MaintenanceTool.verified*.exe')
    ), 'Rollback retires the failed handoff artifacts'
    assert installed.read_bytes() == RELEASES['online'], (
        'Retiring the handoff does not itself remove the canonical installed executable'
    )


@pytest.mark.parametrize(
    ('outcome', 'held'),
    [
        ('writable', None),
        ('writable', WINDOWS_VERIFIED),
        ('protected', None),
        ('restart-refused', None),
        ('busy', None),
        ('failed', None),
    ],
)
def test_windows_control_script_purge_retires_owned_remnants(
    windows_handoff, windows_protocol, monkeypatch, outcome, held
):
    target, installed, _evidence, run = windows_handoff
    owned = [*WINDOWS_HANDOFF_FILES, *WINDOWS_RECOVERY_INPUTS, WINDOWS_NEW_RECOVERY]
    owned.remove(WINDOWS_REMOVED)
    protected = outcome in {'protected', 'restart-refused'}
    result = run(
        mode='update',
        protection='internal' if protected else None,
        purge=owned,
        holdAtPurge=held,
        purgeOutcome=outcome,
        restartFails=outcome == 'restart-refused',
    )
    expected_status = {'busy': 'purge-canceled', 'failed': 'purge-failed'}.get(outcome, 'purged')
    assert result['status'] == expected_status, (
        'A busy removal is cancelled at its running status callback'
    )
    purged = expected_status == 'purged'
    expected_left = ({held} if held else set()) if purged else set(owned)
    assert {name for name in owned if (target / name).exists()} == expected_left, (
        'A successful owner retires every free file and other removals preserve the inputs'
    )
    assert result['warnings'] == (['removalBusy'] if outcome == 'busy' else []), (
        'Only ownership refusal reports a busy removal'
    )
    steps = result['removalSteps']
    if not purged:
        assert not steps and installed.read_bytes() == RELEASES['online'], (
            'A busy or unsuccessful removal leaves the canonical tool and never starts cleanup'
        )
        return
    expected_order = (
        ['rename', 'rename', 'wait', 'purge', 'schedule']
        if protected
        else ['rename', 'wait', 'purge']
    )
    assert [step['action'] for step in steps] == expected_order, (
        'The owner sets aside the running tool, waits for deferred deletion, and then purges'
    )
    if protected:
        assert not steps[0]['ok'] and steps[1]['ok'] and steps[1]['admin'], (
            'A denied rename is retried with the protected installation rights'
        )
    wait = steps[2 if protected else 1]
    assert (
        wait['renamed'] == RELEASE_DIGESTS['online']
        and installed.name not in wait['files']
        and set(owned) <= set(wait['files'])
    ), 'Deferred deletion is waited for after the rename and before purging any inputs'
    residue = target / WINDOWS_REMOVED
    if protected:
        assert residue.read_bytes() == RELEASES['online'], (
            'The protected folder keeps the renamed executable until Windows can delete it'
        )
        deletes = {Path(path) for path in result['restartDeletes']}
        monkeypatch.setattr(windows_protocol, 'windows_restart_deletions', lambda _target: deletes)
        if outcome == 'restart-refused':
            with pytest.raises(RuntimeError, match=re.escape(WINDOWS_REMOVED)):
                windows_protocol.purged(target, target / APP)
        else:
            windows_protocol.purged(target, target / APP)
    else:
        assert not residue.exists() and not result['restartDeletes'], (
            'The unprivileged holder retires its renamed tool without a reboot'
        )


@pytest.fixture
def windows_interrupted_update(windows_handoff, windows_protocol, tmp_path, monkeypatch):
    target, installed, evidence, run = windows_handoff
    seed_windows_recovery(target)
    for release, content in RELEASES.items():
        metadata = tmp_path / release / 'installer.json'
        metadata.parent.mkdir()
        metadata.write_text(
            json.dumps({'maintenance_tool_sha256': hashlib.sha256(content).hexdigest()}),
            encoding='utf-8',
        )

    def qualify(*, inject=True, after_rollback=None):
        result = None

        def failed_update(*_args):
            nonlocal result
            if inject:
                result = run(mode='update', protection='internal', failure='receipt')
            if after_rollback:
                after_rollback()
            return windows_protocol.failure_evidence(evidence, target)

        monkeypatch.setattr(windows_protocol, 'failed_update', failed_update)
        windows_protocol.interrupted_update(
            target, installed, target / 'bin/EasyDiffraction.exe', tmp_path, {'env': {}}
        )
        return result

    return target, evidence, qualify


def test_windows_native_rollback_checks_the_published_candidate_receipt(
    windows_interrupted_update, windows_protocol
):
    target, evidence, qualify = windows_interrupted_update
    result = qualify()
    found = windows_protocol.failure_evidence(evidence, target)
    candidate = Path(result['registered'][0]).name
    expected = (candidate, RELEASE_DIGESTS['failing-26.18'])
    assert result['receiptFile'] == candidate and found['published'] == expected, (
        'After verification the failure receipt identifies the published copy'
    )


@pytest.mark.parametrize(
    'receipt',
    [
        'wrong-digest',
        'unpublished-candidate',
        'digest-outside-block',
        'missing-completion',
        'second-candidate',
        'missing-on-disk',
    ],
)
def test_windows_native_rollback_rejects_unproved_publication(windows_interrupted_update, receipt):
    target, evidence, qualify = windows_interrupted_update
    name = WINDOWS_STAGED if receipt == 'unpublished-candidate' else WINDOWS_VERIFIED
    released = 'online' if receipt in {'wrong-digest', 'digest-outside-block'} else 'failing-26.18'
    digest = hashlib.sha256(RELEASES[released]).hexdigest()
    lines = [f'published {name}']
    if receipt == 'second-candidate':
        lines.append(f'published {WINDOWS_STAGED}')
    lines.extend([f'SHA256 hash of {name}:', digest])
    if receipt != 'missing-completion':
        lines.append('published-end')
    if receipt == 'digest-outside-block':
        lines.append(hashlib.sha256(RELEASES['failing-26.18']).hexdigest())
    listed = WINDOWS_STAGED if receipt == 'missing-on-disk' else name
    evidence.write_text('\n'.join([*lines, str(target / listed)]) + '\n', encoding='utf-8')
    with pytest.raises(RuntimeError, match=r'(?i)unpacked|published|evidence|checked copy'):
        qualify(inject=False)


@pytest.mark.parametrize('artifact', WINDOWS_HANDOFF_FILES)
def test_windows_native_rollback_rejects_surviving_handoff_files(
    windows_interrupted_update, artifact
):
    target, _evidence, qualify = windows_interrupted_update
    with pytest.raises(RuntimeError, match=r'(?i)handoff|left|staged'):
        qualify(after_rollback=lambda: (target / artifact).write_bytes(b'left behind'))


@pytest.mark.parametrize('artifact', WINDOWS_RECOVERY_INPUTS)
def test_windows_native_rollback_rejects_changed_recovery_inputs(
    windows_interrupted_update, artifact
):
    target, _evidence, qualify = windows_interrupted_update
    with pytest.raises(RuntimeError, match='changed the previous recovery inputs'):
        qualify(
            after_rollback=lambda: (target / artifact).write_bytes(b'overwritten previous input')
        )


@pytest.mark.parametrize(
    'artifact',
    [None, *WINDOWS_HANDOFF_FILES, *WINDOWS_FINAL_WRITE_FILES[:1], WINDOWS_PRIOR_RECOVERY],
)
def test_windows_native_qualification_requires_shipped_bytes_and_settled_handoff(
    tmp_path, windows_protocol, artifact
):
    tool = tmp_path / 'MaintenanceTool.exe'
    kept = tmp_path / WINDOWS_NEW_RECOVERY
    record = tmp_path / WINDOWS_RECORD
    new, previous = [
        hashlib.sha256(RELEASES[key]).hexdigest() for key in ('failing-26.18', 'online')
    ]
    tool.write_bytes(RELEASES['failing-26.18'])
    kept.write_bytes(RELEASES['failing-26.18'])
    record.write_text(f'{new}\n{previous}\n', encoding='ascii')

    def qualify():
        windows_protocol.tool_replaced(
            tmp_path, {'maintenance_tool_sha256': new}, wait=0, previous_tool_sha256=previous
        )

    if artifact is None:
        qualify()
        tool.write_bytes(RELEASES['online'])
        with pytest.raises(RuntimeError, match=r'(?i)signed|sha-256|digest'):
            qualify()
    else:
        (tmp_path / artifact).write_bytes(b'left behind')
        with pytest.raises(RuntimeError, match=r'handoff|left|staged'):
            qualify()


@pytest.mark.parametrize(
    'fault', ['no-record', 'wrong-prior-digest', 'no-kept-copy', 'bad-kept-copy']
)
def test_windows_native_qualification_requires_recovery_material(
    tmp_path, windows_protocol, fault
):
    new, previous, unrelated = [
        hashlib.sha256(RELEASES[key]).hexdigest() for key in ('failing-26.18', 'online', 'offline')
    ]
    (tmp_path / 'MaintenanceTool.exe').write_bytes(RELEASES['failing-26.18'])
    if fault != 'no-kept-copy':
        kept_release = 'online' if fault == 'bad-kept-copy' else 'failing-26.18'
        (tmp_path / WINDOWS_NEW_RECOVERY).write_bytes(RELEASES[kept_release])
    if fault != 'no-record':
        prior = unrelated if fault == 'wrong-prior-digest' else previous
        (tmp_path / WINDOWS_RECORD).write_text(f'{new}\n{prior}\n', encoding='ascii')
    match = 'recovery copy' if fault.endswith('kept-copy') else 'record'
    with pytest.raises(RuntimeError, match=match):
        windows_protocol.tool_replaced(
            tmp_path, {'maintenance_tool_sha256': new}, wait=0, previous_tool_sha256=previous
        )


@pytest.mark.parametrize(
    ('style', 'expected_prior'),
    [
        ('crlf', 'online'),
        ('no-final-break', 'online'),
        ('records-previous', 'online'),
        ('unnamed-tool', 'none'),
        ('invalid-field', 'none'),
        ('bom', 'none'),
        ('interior-empty-line', 'none'),
        ('trailing-empty-line', 'none'),
        ('overlong-record', 'none'),
    ],
)
def test_windows_update_records_the_predecessor_only_when_authorized(
    windows_handoff, windows_protocol, style, expected_prior
):
    target, _installed, _evidence, run = windows_handoff
    record = target / WINDOWS_RECORD
    online = RELEASE_DIGESTS['online'].encode('ascii')
    offline = RELEASE_DIGESTS['offline'].encode('ascii')
    raw = {
        'crlf': online + b'\r\nnone\r\n',
        'no-final-break': online + b'\nnone',
        'records-previous': offline + b'\n' + online + b'\n',
        'unnamed-tool': offline + b'\nnone\n',
        'invalid-field': online + b'\ninvalid\n',
        'bom': b'\xef\xbb\xbf' + online + b'\nnone\n',
        'interior-empty-line': online + b'\n\nnone\n',
        'trailing-empty-line': online + b'\nnone\n\n',
        'overlong-record': (online + b'\nnone\n').ljust(257, b'\n'),
    }
    record.write_bytes(raw[style])
    expected = RELEASE_DIGESTS.get(expected_prior, expected_prior)
    observed = windows_protocol.windows_previous_digest(target, RELEASE_DIGESTS['online'])
    assert observed == expected, 'Native qualification uses the exact bytes of the prior record'
    run(mode='update', protection='internal')
    assert record.read_text(encoding='ascii').splitlines() == [
        RELEASE_DIGESTS['failing-26.18'],
        expected,
    ], 'The new record can authorize only a predecessor recognized by a valid prior record'


@pytest.mark.parametrize(
    ('failure', 'status'),
    [
        ('before-check', 'canceled-before-check'),
        ('receipt', 'canceled-after-check'),
        (None, 'finished'),
    ],
    ids=['before-verification', 'after-verification', 'commit'],
)
def test_windows_unrecorded_update_publishes_recovery_only_after_commit(
    windows_handoff, windows_protocol, failure, status
):
    target, installed, evidence, run = windows_handoff
    old_recovery = target / WINDOWS_PRIOR_RECOVERY
    old_recovery.write_bytes(RELEASES['online'])
    old_digest = RELEASE_DIGESTS['online']
    new_digest = RELEASE_DIGESTS['failing-26.18']
    assert windows_protocol.windows_previous_digest(target, old_digest) == 'none', (
        'An executable without a valid prior record cannot supply P'
    )
    result = run(mode='update', protection='internal', failure=failure)
    assert result['status'] == status, (
        'The update reaches the selected publication or failure point'
    )
    assert result['recordAtCommit'] is None and not result['recoveryAtCommit'], (
        'Verification leaves an unrecorded installation without a record or new recovery copy'
    )
    if failure == 'receipt':
        candidate = Path(result['registered'][0]).name
        receipt = windows_protocol.failure_evidence(evidence, target)
        assert receipt['published'] == (candidate, new_digest), (
            "The late cancellation receipt identifies this run's verified candidate"
        )
    if failure is None:
        windows_protocol.verify_windows_record(target, new_digest, 'none')
        assert (target / WINDOWS_NEW_RECOVERY).read_bytes() == RELEASES['failing-26.18'], (
            'The committed record has its digest-named copy'
        )
    else:
        assert (
            not (target / WINDOWS_RECORD).exists() and not (target / WINDOWS_NEW_RECOVERY).exists()
        ), 'Rollback leaves the record and new recovery copy absent'
        assert old_recovery.read_bytes() == RELEASES['online'] and not result['replacement'], (
            'Cancellation keeps the previous recovery copy and retires the new candidate'
        )
    assert installed.read_bytes() == RELEASES['online'], (
        'The installer leaves the running executable in place until IFW finalizes the update'
    )


def test_windows_early_cancel_preserves_unreadable_preexisting_recovery_inputs(windows_handoff):
    target, _installed, _evidence, run = windows_handoff
    previous = seed_windows_recovery(target)
    previous[WINDOWS_NEW_RECOVERY] = RELEASES['failing-26.18']
    (target / WINDOWS_NEW_RECOVERY).write_bytes(previous[WINDOWS_NEW_RECOVERY])
    result = run(
        mode='update', protection='internal', failure='before-check', recordReadFailed=True
    )
    assert result['status'] == 'canceled-before-check', (
        'The update cancels before publishing anything'
    )
    remaining = {
        name: (target / name).read_bytes() for name in previous if (target / name).is_file()
    }
    assert remaining == previous, (
        'A failed record read leaves pre-existing recovery files outside the cancelled run'
    )


@pytest.mark.parametrize('artifact', [None, *WINDOWS_HANDOFF_FILES, *WINDOWS_RECOVERY_INPUTS])
def test_windows_native_purge_rejects_owned_remnants(
    tmp_path, windows_protocol, monkeypatch, artifact
):
    installed = tmp_path / APP
    monkeypatch.setattr(windows_protocol, 'windows_restart_deletions', lambda _target: set())
    (tmp_path / 'UserFile.txt').write_bytes(b'user data')
    if artifact is None:
        windows_protocol.purged(tmp_path, installed)
    else:
        (tmp_path / artifact).write_bytes(b'left behind')
        with pytest.raises(RuntimeError, match=r'(?i)purge left'):
            windows_protocol.purged(tmp_path, installed)


@pytest.mark.parametrize('queued', ['file-only', 'folder-only', 'rename', 'both'])
def test_windows_native_purge_qualifies_both_reboot_deletions(
    tmp_path, windows_protocol, monkeypatch, queued
):
    removed = tmp_path / WINDOWS_REMOVED
    removed.write_bytes(RELEASES['online'])
    entries = {
        'file-only': [(removed, '')],
        'folder-only': [(tmp_path, '')],
        'rename': [(removed, str(removed.with_suffix('.old'))), (tmp_path, '')],
        'both': [(removed, ''), (tmp_path, '')],
    }
    raw = (
        ''.join(f'\\??\\{source}\0{destination}\0' for source, destination in entries[queued])
        + '\0'
    ).encode('utf-16-le')
    monkeypatch.setattr(
        windows_protocol,
        'windows_restart_deletions',
        lambda target: windows_protocol.windows_queued_deletions(target, raw),
    )
    if queued == 'both':
        windows_protocol.purged(tmp_path, tmp_path / APP)
    else:
        with pytest.raises(RuntimeError, match=re.escape(WINDOWS_REMOVED)):
            windows_protocol.purged(tmp_path, tmp_path / APP)


def write_runtime(root, runtime_bytes):
    library = root / LIBRARY
    library.parent.mkdir(parents=True)
    library.write_bytes(runtime_bytes)
    (root / RUNTIME / 'dependencies.json').write_text(
        json.dumps({library.name: hashlib.sha256(runtime_bytes).hexdigest()}), encoding='utf-8'
    )


def packaged_source(tmp_path, version, runtime_bytes, monkeypatch):
    work = tmp_path / version
    stage = work / 'stage'
    (stage / APP).parent.mkdir(parents=True)
    (stage / APP).write_text(version, encoding='utf-8')
    assistant = stage / package.ASSISTANT_RUNTIME / 'assistant.txt'
    assistant.parent.mkdir(parents=True)
    assistant.write_bytes(b'independent assistant payload')
    write_runtime(work, runtime_bytes)

    monkeypatch.setattr(
        package,
        'linux_installer_runtime',
        lambda *_args: (work / 'installerbase', work / RUNTIME, {}),
    )
    output = work / 'package'
    package.package_app(stage, work / 'tools', output, version)
    return output / 'source/packages'


def install_linux_tool_runtime(packages, target):
    tool_component = packages / 'org.easydiffraction.app.maintenancetool'
    if not tool_component.is_dir():
        return
    shutil.copytree(tool_component / 'data', target, dirs_exist_ok=True)
    script = tool_component / 'meta/maintenancescript.qs'
    result = subprocess.run(
        ['node', '-e', REGISTER_OPERATIONS, script],
        capture_output=True,
        text=True,
        timeout=4,
        check=False,
    )
    assert result.returncode == 0, 'The shipped Linux component registers its install operations'
    operations = json.loads(result.stdout)
    assert len(operations) == 1 and operations[0][0] == 'Execute', (
        'Installing the tool component runs the emitted operation to put its runtime in place'
    )
    operation = operations[0]
    command = [arg.replace('@TargetDir@', str(target)) for arg in operation[1:]]
    installed = subprocess.run(command[: command.index('UNDOEXECUTE')], timeout=4, check=False)
    assert installed.returncode == 0, (
        'The emitted install operation puts the tool runtime in place'
    )


def remove_extracted_files(payload, target):
    """An Extract undo removes the files that operation put in the installation."""
    for entry in payload.rglob('*'):
        if entry.is_file():
            (target / entry.relative_to(payload)).unlink(missing_ok=True)


@pytest.fixture
def linux_packaging(tmp_path, monkeypatch):
    monkeypatch.setattr(package, 'SYSTEM', 'linux')
    monkeypatch.setattr(package, 'SUFFIX', '')
    monkeypatch.setattr(package, 'write_resources', lambda *_args: None)
    monkeypatch.setattr(package, 'run', lambda *_args, **_kwargs: None)
    download = tmp_path / 'installer-download'
    download.write_bytes(b'local installer transport marker')
    monkeypatch.setattr(package, 'deliver_installer', lambda *_args: download)


def maintenance_probe(target):
    tool = target / 'MaintenanceTool'
    tool.write_bytes(b'#!/bin/sh\nexec /bin/cat "${0%/*}/installer-runtime/lib/libQt6Core.so.6"\n')
    tool.chmod(0o755)
    return tool


@pytest.mark.skipif(
    sys.platform == 'win32', reason='Exercises the Linux POSIX installer operation'
)
@pytest.mark.usefixtures('linux_packaging')
def test_linux_tool_starts_with_its_original_runtime_after_the_app_update_is_undone(
    tmp_path, monkeypatch
):
    installed_runtime = b'runtime of the installed maintenance tool\n'
    installed_pkg = packaged_source(tmp_path, '26.17', installed_runtime, monkeypatch)
    incoming_pkg = packaged_source(tmp_path, '26.18', b'runtime from the update\n', monkeypatch)
    old_app = installed_pkg / package.APP_COMPONENT / 'data'
    new_app = incoming_pkg / package.APP_COMPONENT / 'data'
    target = tmp_path / 'installed app'
    shutil.copytree(old_app, target)
    install_linux_tool_runtime(installed_pkg, target)

    tool = maintenance_probe(target)
    tool_bytes = tool.read_bytes()
    before = subprocess.run([tool], capture_output=True, timeout=4, check=False)
    assert (before.returncode, before.stdout) == (0, installed_runtime), (
        'The starting Linux Maintenance Tool can load the original bundled runtime'
    )

    # IFW first undoes the installed app's saved extraction, then undoes the failed app update.
    # Only the app component ran at the point of failure in the Linux protocol. The original
    # runtime must survive both actions if its component, rather than the app, owns it.
    remove_extracted_files(old_app, target)
    shutil.copytree(new_app, target, dirs_exist_ok=True)
    assert (target / APP).read_text(encoding='utf-8') == '26.18', (
        'The new app was unpacked before the failure that triggers rollback'
    )
    remove_extracted_files(new_app, target)
    assert not (target / APP).exists(), 'The failed update rolls back the new app payload'
    assert tool.read_bytes() == tool_bytes and os.access(tool, os.X_OK), (
        'Rollback keeps the original Linux Maintenance Tool executable'
    )
    after = subprocess.run([tool], capture_output=True, timeout=4, check=False)
    assert (after.returncode, after.stdout) == (0, installed_runtime), (
        'After app rollback the Linux Maintenance Tool starts with its original bundled Qt runtime'
    )
    package.verify_installed_maintenance_tool(target, {})


@pytest.mark.skipif(
    sys.platform == 'win32', reason='Exercises the Linux POSIX installer operation'
)
@pytest.mark.usefixtures('linux_packaging')
def test_failed_first_linux_update_preserves_the_released_tools_runtime(tmp_path, monkeypatch):
    # v2026.11.27's package.py put installer-runtime in the app component's Extract.
    released_app = tmp_path / 'released app payload'
    (released_app / APP).parent.mkdir(parents=True)
    (released_app / APP).write_text('2026.11.27', encoding='utf-8')
    original_runtime = b'runtime of the released maintenance tool\n'
    write_runtime(released_app, original_runtime)

    incoming = packaged_source(tmp_path, '26.18', b'runtime from the update\n', monkeypatch)
    target = tmp_path / 'installed app'
    shutil.copytree(released_app, target)
    tool = maintenance_probe(target)
    tool_bytes = tool.read_bytes()
    before = subprocess.run([tool], capture_output=True, timeout=4, check=False)
    assert (before.returncode, before.stdout) == (0, original_runtime), (
        'The released Maintenance Tool starts before its first update'
    )

    result = subprocess.run(
        [
            'node', '-e', LEGACY_UPDATE, target, released_app, incoming,
            APP.as_posix(), package.APP_COMPONENT, 'org.easydiffraction.app.maintenancetool',
        ],
        capture_output=True,
        timeout=4,
        check=False,
    )  # fmt: skip
    assert (result.returncode, result.stdout) == (0, b'26.18'), (
        'The first update reaches the injected failure after extracting the new app'
        + result.stderr.decode(errors='replace')
    )
    assert (
        not (target / APP).exists()
        and tool.read_bytes() == tool_bytes
        and os.access(tool, os.X_OK)
    ), 'First-update rollback removes the new app and preserves the released executable and mode'
    after = subprocess.run([tool], capture_output=True, timeout=4, check=False)
    assert (after.returncode, after.stdout) == (0, original_runtime), (
        'A failed first update off 2026.11 leaves its tool able to load its original Qt runtime'
    )
    assert not any(
        (target / name).exists()
        for name in ('installer-runtime.old', 'installer-runtime.old-token', 'maintenance-update')
    ), 'Rollback consumes the runtime backup and releases the failed update staging'
