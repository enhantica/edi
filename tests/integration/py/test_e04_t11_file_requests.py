"""Browser requests retain their initiating action and project.

These fast seam checks guard every receiver.
The browser harness exercises real folder overlap, replacement and file imports.
"""

import os
import re
import subprocess
from functools import lru_cache
from pathlib import Path

import pytest

from tests.integration.py.test_scan_app_contract import block, item, lexical_mask, spans

ROOT = Path(__file__).resolve().parents[3]
PATHS = {
    'header': 'app/src/web_files.hpp',
    'source': 'app/src/web_files.cpp',
    'folder': 'app/qml/Pages/Project/GetStartedGroup.qml',
    'state': 'app/qml/Globals/AppState.qml',
    'window': 'app/qml/Main.qml',
    'structure': 'app/qml/Pages/Structure/StructuresGroup.qml',
    'experiment': 'app/qml/Pages/Experiment/ExperimentsGroup.qml',
    'session': 'app/src/session.cpp',
    'storage': 'app/src/web_storage.cpp',
    'native': 'app/src/app_info.cpp',
}


def sources():
    base = os.environ.get('EDI_E04_T11_SOURCE_BASE')
    if base:
        if base != '65a31a98':
            raise ValueError('only the frozen pre-repair red control is selectable')
        return {
            key: subprocess.check_output(['git', 'show', f'{base}:{path}'], cwd=ROOT, text=True)
            if key not in {'session', 'storage'}
            else ''
            for key, path in PATHS.items()
        }
    return {key: (ROOT / path).read_text() for key, path in PATHS.items()}


@lru_cache(maxsize=64)
def compact(text):
    # Whitespace and comments do not decide request ownership. Literal words,
    # method arguments, branches and every guard token remain required.
    return re.sub(r'\s+', '', lexical_mask(text))


@lru_cache(maxsize=64)
def compact_block(text, marker):
    # Escape controls edit one source at a time. Reparse only the changed text.
    return compact(block(text, marker))


def violations(text, case):
    if 'ApplicationInfo.formFilesOpened(request, files, false)' not in text['structure']:
        return legacy_violations(text, case)
    code = {key: compact(value) for key, value in text.items()}
    native = text['native']
    completed = compact_block(native, 'void ApplicationInfo::formFilesOpened(')
    cancelled = compact_block(native, 'void ApplicationInfo::formFilesCancelled(')
    load = compact_block(native, 'void ApplicationInfo::loadFormFiles(')
    request = compact_block(text['session'], 'Session::openRequest(')
    receiver = compact_block(text['session'], 'WebStorage::Answer Session::webOpenAnswer(')
    stored = compact_block(text['session'], 'void Session::openStoredProject(')
    replacement = compact_block(text['session'], 'bool Session::replaceProject(')
    problems = []

    def needs(body, fragment, symptom):
        if compact(fragment) not in body:
            problems.append(symptom)

    if case == 'cancel-then-other-page':
        for signal in ('filesOpened', 'failed', 'cancelled'):
            needs(code['header'], 'void ' + signal + '(int request', 'terminal signal identity')
        needs(code['source'], 'emit self->cancelled(request)', 'dismissed picker identity')
        for page, experiments in (('structure', 'false'), ('experiment', 'true')):
            for event in ('Failed', 'Cancelled'):
                needs(code[page], 'function on' + event + '(request)', page + ' terminal identity')
                needs(
                    code[page],
                    'ApplicationInfo.formFilesCancelled(request,' + experiments + ')',
                    page + ' native cancellation routing',
                )
            needs(
                code[page],
                'ApplicationInfo.formFilesOpened(request,files,' + experiments + ')',
                page + ' native completion routing',
            )
        for body in (completed, cancelled):
            needs(
                body,
                'if (!projectFieldIs(f,"group","webRequest",request)) return;',
                'completion/cancellation refuses a foreign request before changing state',
            )
            needs(
                body,
                'projectWrite(f,"group","webRequest",QJSValue(0))',
                'terminal completion consumes its request once',
            )
    if case in {'cancel-then-other-page', 'replacement-during-upload'}:
        for page in ('structure', 'experiment'):
            needs(
                code[page],
                'property var webRequestProject:',
                page + ' must declare the native receiver project-identity storage',
            )
        needs(
            load,
            'const auto project = assistantContextField(f, "group", "project")',
            'capture the initiating current project before publishing request ownership',
        )
        needs(
            load,
            'assistantMemberWrite(f,group,"webRequestProject",project)',
            'capture initiating project',
        )
        needs(
            completed,
            'if (!projectFieldIs(f,"group","webRequestProject",current)) return;',
            'completion refuses a different/closed project',
        )
        needs(
            completed,
            'if (assistantContextField(f,"group","project").isNull()) return;',
            'completion refuses a closed project before loading',
        )
    if case == 'structure-cardinality':
        for page, multiple in (('structure', 'false'), ('experiment', 'true')):
            needs(
                code[page],
                'ApplicationInfo.loadFormFiles(' + multiple + ')',
                page + ' declares its actual native picker cardinality',
            )
        needs(
            load,
            'QJSValue(experiments ? QStringLiteral(".cif,.edi") : '
            'QStringLiteral(".cif,.mcif,.edi")),QJSValue(experiments)',
            'native chooser passes its declared filter and cardinality',
        )
        needs(
            code['source'],
            'multiple ? QWasmLocalFileAccess::FileSelectMode::MultipleFiles : '
            'QWasmLocalFileAccess::FileSelectMode::SingleFile',
            'platform chooser cardinality',
        )
    if case in {'overlapping-folder-uploads', 'replacement-during-upload'}:
        native_project_checks(
            text, code, (request, receiver, stored, replacement), needs, problems
        )
    return problems


@lru_cache(maxsize=16)
def connection_handler(window, marker, target):
    position = lexical_mask(window, strings=True).find(marker)
    if position < 0:
        return ''
    start, end = min(
        ((a, b) for a, b in spans(window) if a < position < b),
        key=lambda span: span[1] - span[0],
    )
    connection = window[start:end]
    if not re.match(r'\{\s*target:\s*' + re.escape(target) + r'\b', lexical_mask(connection)):
        return ''
    return compact_block(connection, marker)


def native_project_checks(text, code, owners, needs, problems):
    folder, window = text['folder'], text['window']
    request, receiver, stored, replacement = owners
    for destination, zip_route in [('folder', 'false'), ('zip', 'true')]:
        control = 'project.load.' + destination
        if f'objectName: "{control}"' not in folder:
            problems.append('actual Load menu declares its ' + destination + ' action')
            continue
        needs(
            compact(item(folder, control)),
            f'onTriggered: group.openProject({zip_route})',
            'Load menu keeps the ' + destination + ' choice',
        )
    needs(
        compact_block(folder, 'function openProject(zip)'),
        'AppState.openProjectRequested(zip)',
        'Load forwards the selected folder or zip to the window',
    )
    needs(
        compact(item(folder, 'project.load.menu')),
        'item.triggered.connect(() => group.importProject(importer))',
        'Each generated Import entry forwards its actual importer',
    )
    needs(
        compact_block(folder, 'function importProject(importer)'),
        'AppState.importProjectRequested(importer)',
        'Import forwards the selected descriptor to the window',
    )
    needs(code['state'], 'signal openProjectRequested(bool zip)', 'AppState declares Open')
    needs(code['state'], 'signal importProjectRequested(var importer)', 'AppState declares Import')
    needs(
        compact_block(
            text['state'], 'function afterChanges(action, abandoned, creating, closing)'
        ),
        'ApplicationInfo.afterProjectChanges(action, abandoned, creating === true, closing ?? "")',
        'Window requests reach the real unsaved-changes guard',
    )
    needs(
        compact_block(window, 'AppDialog {\n        id: unsavedChanges'),
        'onDiscarded: ApplicationInfo.discardUnsavedProject()',
        'The actual window prompt runs the Discard continuation',
    )
    open_handler = connection_handler(window, 'function onOpenProjectRequested(zip)', 'AppState')
    for operation in (
        'tutorialPanel.ownsProjectChooser(zip)?tutorialPanel.run:-1',
        'tutorialPanel.browserChooserGuard(zip)',
        'const choose=()=>{if(WebFiles.available){const kind=zip?"file":"folder";',
        (
            'if(browserGuard!==null)Session.openWebProject(kind,browserGuard);'
            'else Session.openWebProject(kind);'
        ),
        'const dialog=zip?openZipDialog:openFolderDialog',
        'dialog.tutorialRun=tutorialRun',
        'Qt.callLater(()=>dialog.open())',
        'if(tutorialRun>=0)choose();else AppState.afterChanges(choose);',
    ):
        needs(
            open_handler, operation, 'The window guard preserves the native and Web Open choices'
        )
    import_project_checks(window, text['session'], text['source'], needs)
    needs(code['session'], 'fresh_archive_directory("web")', 'fresh root per read')
    needs(
        code['session'],
        'pickOpen(kind,root,webOpenAnswer(root,true,false,tutorialOwnsChooser))',
        'live Open receiver',
    )
    needs(code['storage'], 'jobs_.insert(++last_,std::move(reply))', 'unique picker owner')
    needs(code['storage'], 'const Reply done=jobs_.take(job)', 'one terminal callback')
    needs(receiver, 'current=openRequest(root)', 'Open binds the common replacement guard')
    needs(
        stored,
        'load(key,recovery,root,webOpenAnswer(root,false,recovery))',
        'Recent/recovery binds that same receiver and common guard',
    )
    receiver_guard = receiver.find('if(!receiver)return;')
    request_guard = receiver.find('if(!current(answer))return;')
    load_at = receiver.find('openWebCopy(answer.path,place,beforeAdoption)')
    if not 0 <= receiver_guard < request_guard < load_at:
        problems.append('receiver rejects obsolete input before project replacement')
    needs(replacement, '++open_request_;', 'every replacement retires pending reads')
    for fragment in (
        'const quint64 request=++open_request_;',
        'const QPointer<ProjectViewModel> before=project_;',
        'const quint64 revision=project_!=nullptr?project_->revision():0;',
        '[this,receiver,root,request,before,revision]',
        'receiver && request==open_request_ && before==project_',
    ):
        needs(
            request,
            fragment,
            'common guard captures and checks lifetime/generation/project/revision',
        )
    positions = [
        request.find(compact(fragment))
        for fragment in (
            'if(!current())return false;',
            'if(!answer.ok)',
            'project_->modified()&&project_->revision()!=revision',
            'return true;',
        )
    ]
    if min(positions) < 0 or positions != sorted(positions):
        problems.append('identity, failed-answer and changed-project guards precede acceptance')
    for fragment in (
        'if(!answer.cancelled)',
        'if(current())emit loadFailed(last_error_, report(nullptr));',
        'if(web_copy_!=root)QDir(root).removeRecursively();',
        'was not opened: the open project was changed while it was read',
    ):
        needs(request, fragment, 'current refusal cleans only its copy and explains the loss')


def import_project_checks(window, session, web_files, needs):
    import_handler = connection_handler(
        window, 'function onImportProjectRequested(importer)', 'AppState'
    )
    needs(
        import_handler,
        'AppState.afterChanges(() => { if (WebFiles.available) {',
        'Import chooses its web or desktop picker inside the unsaved-changes guard',
    )
    needs(
        import_handler,
        'importDialog.importer = importer; Qt.callLater(() => importDialog.open()); });',
        'Desktop Import opens its dialog with the selected descriptor',
    )
    needs(
        import_handler,
        'Session.expectImport(WebFiles.openFiles(importer.webAccept, importer.webSeveral), '
        'importer.program); return;',
        'Web Import binds the selected program to its browser chooser request',
    )
    import_result = connection_handler(
        window, 'function onFilesOpened(request, files)', 'WebFiles'
    )
    needs(
        import_result,
        'Session.importUploaded(request, files);',
        'Import forwards the picked files',
    )
    expected_import = compact_block(session, 'void Session::expectImport(')
    completed_import = compact_block(session, 'void Session::importUploaded(')
    open_import = compact_block(session, 'bool Session::openImport(')
    needs(
        expected_import,
        'request, program, ++open_request_, project_, project_ != nullptr ? project_->revision()',
        'The import captures the picker, program, open generation, project and revision',
    )
    for operation, requirement in (
        (
            'if (request == 0 || request != awaited_import_.request) return;',
            'Only the matching browser request can complete the import',
        ),
        (
            'std::exchange(awaited_import_, {})',
            'The selected upload can complete its import only once',
        ),
        (
            (
                'if (import.open == open_request_ && import.project == project_) '
                '(void)openImport(import, files);'
            ),
            'The upload may replace only the same project in the same open generation',
        ),
    ):
        needs(completed_import, operation, requirement)
    needs(
        open_import,
        'project_->modified() && project_->revision() != import.revision',
        'A changed project keeps its new edits when the selected upload arrives',
    )
    needs(
        compact_block(web_files, 'int WebFiles::openFiles('),
        'if (batch->written.size() == batch->expected && self->finish(request)) { '
        'self->deliverFiles(request, std::move(batch->upload), batch->written);',
        'The terminal chooser answer transfers the upload owner with the selected files',
    )
    needs(
        compact_block(web_files, 'void WebFiles::deliverFiles('),
        'const auto held = std::move(upload); emit filesOpened(request, files);',
        'WebFiles holds the copied files through delivery and lets go when the answer returns',
    )
    released = compact_block(web_files, 'WebUpload::~WebUpload()')
    needs(
        released,
        'if (!within(all.reported, folder_) || !QFileInfo(all.reported).isFile()) { '
        'QDir(folder_).removeRecursively(); return; }',
        'The final upload owner removes the directory when there is no reported file to retain',
    )
    needs(
        released,
        'if (clean_path(file) != all.reported) QFile::remove(file);',
        'A report retains only its selected failure file from the released upload',
    )


def legacy_violations(text, case):
    """Check request ownership independently of the signal implementation."""
    text = {key: re.sub(r'/\*[\s\S]*?\*/|//[^\n]*', '', body) for key, body in text.items()}

    def section(key, marker):
        return block(text[key], marker) if marker in text[key] else ''

    opener = section('session', 'void Session::openWebProject(')
    receiver = section('session', 'WebStorage::Answer Session::webOpenAnswer(')
    stored = section('session', 'void Session::openStoredProject(')
    request = section('session', 'Session::openRequest(')
    replacement = section('session', 'void Session::replaceProject(')
    picker = section('storage', 'void WebStorage::pickOpen(')
    begin = section('storage', 'int WebStorage::begin(Reply reply)')
    finish = section('storage', 'void WebStorage::finish(')
    specs = {
        'cancel-then-other-page': [
            *[
                (text['header'], rf'void {signal}\(int request[,)]', 'terminal signal identity')
                for signal in ('filesOpened', 'failed', 'cancelled')
            ],
            (text['source'], r'emit self->cancelled\(request\)', 'dismissed data picker'),
            *[
                (text[page], rf'function on{signal}\(request\b', f'{page} terminal ownership')
                for page in ('structure', 'experiment')
                for signal in ('FilesOpened', 'Failed', 'Cancelled')
            ],
            *[
                (text[page], r'request !== group.webRequest', f'{page} completion ownership')
                for page in ('structure', 'experiment')
            ],
        ],
        'overlapping-folder-uploads': [
            (
                text['folder'],
                r'Session\.openWebProject\(kind, browserGuard\)',
                'actual Open dialog route',
            ),
            (opener, r'fresh_archive_directory\("web"\)', 'separate folder root per request'),
            (
                opener,
                r'pickOpen\(kind, root, webOpenAnswer\(root, true, false, tutorialOwnsChooser\)\)',
                'actual folder receiver',
            ),
            (
                picker,
                r'edi_storage_pick_open\(begin\(std::move\(answer\)\)',
                'picker callback identity',
            ),
            (begin, re.escape('jobs_.insert(++last_, std::move(reply))'), 'unique request owner'),
            (
                finish,
                re.escape('const Reply done = jobs_.take(job)'),
                'one terminal callback per request',
            ),
            (
                receiver,
                r'\[this, root, current = openRequest\(root\)\]',
                'actual receiver owns the shared request guard',
            ),
            (
                request,
                r'\[this, root, request, before, revision\]',
                'guard captures folder, generation, project and edit revision',
            ),
        ],
        'replacement-during-upload': [
            (
                request,
                re.escape('const QPointer<ProjectViewModel> before = project_'),
                'folder initiating project',
            ),
            (
                request,
                re.escape('if (request != open_request_ || before != project_ || !answer.ok)'),
                'folder completion project ownership',
            ),
            (
                request,
                re.escape('request == open_request_ && before == project_ && !answer.cancelled'),
                'only a current non-cancelled failure may report an error',
            ),
            (
                opener,
                re.escape('webOpenAnswer(root, true, false, tutorialOwnsChooser)'),
                'replacement guard belongs to the actual receiver',
            ),
            *[
                (text[page], re.escape(binding), f'{page} initiating project')
                for page in ('structure', 'experiment')
                for owner in ['group.project']
                for binding in (
                    f'group.webRequestProject = {owner}',
                    f'{owner} === group.webRequestProject',
                )
            ],
        ],
        'structure-cardinality': [
            (text['structure'], r'openFiles\("\.cif,\.edi", false\)', 'one Structure file'),
            (text['experiment'], r'openFiles\("\.cif,\.edi", true\)', 'Experiment batch'),
            (
                text['source'],
                (
                    r'multiple\s*\?\s*QWasmLocalFileAccess::FileSelectMode::MultipleFiles\s*:\s*'
                    r'QWasmLocalFileAccess::FileSelectMode::SingleFile'
                ),
                'caller chooser cardinality',
            ),
        ],
    }
    problems = [message for body, pattern, message in specs[case] if not re.search(pattern, body)]
    return problems + project_request_violations(receiver, stored, request, replacement, case)


def project_request_violations(receiver, stored, request, replacement, case):
    """Trace both callers through the common generation/project/revision guard."""
    problems = []
    if case == 'overlapping-folder-uploads':
        # Open, Recent and recovery create the same guard before the async read.
        for route, body in [('Open', receiver), ('Recent/recovery', stored)]:
            if 'current = openRequest(root)' not in body:
                problems.append(route + ' uses the shared replacement intent factory')
            guard = body.find('if (!current(answer))')
            load = body.find('openWebCopy(')
            if guard < 0 or load < 0 or guard > load:
                problems.append(route + ' rejects obsolete intent before project replacement')
        if 'const quint64 request = ++open_request_;' not in request:
            problems.append('the shared guard advances replacement intent before reading')
        if '++open_request_;' not in replacement:
            problems.append('every replacement route supersedes outstanding browser reads')
        if 'request != open_request_' not in request:
            problems.append('the shared guard rejects an older read generation')
    if case == 'replacement-during-upload':
        for route, body in [('Open', receiver), ('Recent/recovery', stored)]:
            guard = body.find('if (!current(answer))')
            load = body.find('openWebCopy(answer.path, place)')
            if 'current = openRequest(root)' not in body or guard < 0 or load < 0 or guard > load:
                problems.append(route + ' checks the actual receiver before replacement')
        rejection = request.find(
            'if (request != open_request_ || before != project_ || !answer.ok)'
        )
        edited = request.find('project_->modified() && project_->revision() != revision')
        accepted = request.find('return true;')
        if min(rejection, edited, accepted) < 0 or not rejection < edited < accepted:
            problems.append('generation, different-project and edits guards precede acceptance')
        if (
            'const quint64 revision = project_ != nullptr ? project_->revision() : 0;'
            not in request
        ):
            problems.append('the initiating edit revision is captured before the read')
        required = (
            'QDir(root).removeRecursively()',
            'emit loadFailed(last_error_)',
            'was not opened: the open project was changed while it was read',
        )
        problems.extend(
            'the shared refusal cleans the copy and explains edited-read loss'
            for message in required
            if message not in request
        )
    return problems


@pytest.mark.parametrize(
    'case',
    [
        'cancel-then-other-page',
        'overlapping-folder-uploads',
        'replacement-during-upload',
        'structure-cardinality',
    ],
)
def test_every_browser_file_receiver_preserves_request_ownership(case):
    text = sources()
    assert not violations(text, case), (
        'obsolete browser input must never reach the wrong action/project; '
        + '; '.join(violations(text, case))
    )
    # Every named route has an exercised escape control.
    escapes = {
        'cancel-then-other-page': [
            ('native', '!projectFieldIs(f, "group", "webRequest", request)', 'false'),
            ('experiment', 'function onCancelled(request)', 'function onOther(request)'),
            ('source', 'emit self->cancelled(request)', 'emit self->failed(request, {})'),
        ],
        'overlapping-folder-uploads': [
            ('folder', 'group.openProject(false)', 'group.openProject(true)'),
            ('folder', 'group.openProject(true)', 'group.openProject(false)'),
            (
                'window',
                'const kind = zip ? "file" : "folder";',
                'const kind = "file";',
            ),
            (
                'folder',
                'AppState.openProjectRequested(zip)',
                'AppState.openProjectRequested(true)',
            ),
            (
                'folder',
                'AppState.importProjectRequested(importer)',
                'AppState.importProjectRequested(null)',
            ),
            (
                'window',
                'function onOpenProjectRequested(zip) {',
                'function onOtherRequested(zip) {',
            ),
            (
                'window',
                'const choose = () => {\n                if (WebFiles.available) {',
                (
                    'const choose = () => {\n                if (!life.alive) return;\n'
                    '                if (WebFiles.available) {'
                ),
            ),
            ('window', 'importDialog.importer = importer', 'importDialog.importer = null'),
            (
                'window',
                'WebFiles.openFiles(importer.webAccept, importer.webSeveral)',
                'WebFiles.openFiles("", false)',
            ),
            (
                'window',
                'Session.importUploaded(request, files)',
                'Session.importUploaded(request, [])',
            ),
            (
                'session',
                'request != awaited_import_.request',
                'false',
            ),
            ('session', 'std::exchange(awaited_import_, {})', 'awaited_import_'),
            ('session', 'import.open == open_request_', 'true'),
            ('session', 'import.project == project_', 'true'),
            ('session', 'project_->revision() != import.revision', 'false'),
            ('source', 'std::move(batch->upload)', 'batch->upload'),
            (
                'source',
                'const auto held = std::move(upload);\n    emit filesOpened(request, files);',
                'upload.reset();\n    emit filesOpened(request, files);',
            ),
            ('source', 'QDir(folder_).removeRecursively();', ''),
            ('source', 'if (clean_path(file) != all.reported) QFile::remove(file);', ''),
            ('storage', 'jobs_.take(job)', 'jobs_.value(job)'),
            (
                'storage',
                'jobs_.insert(++last_, std::move(reply))',
                'jobs_.insert(1, std::move(reply))',
            ),
            (
                'session',
                'pickOpen(kind, root, webOpenAnswer(root, true, false, tutorialOwnsChooser))',
                'pickOpen(kind, root, unusedAnswer(root))',
            ),
            ('session', 'fresh_archive_directory("web")', 'shared_archive_directory("web")'),
            ('session', 'request=++open_request_', 'request=open_request_'),
            ('session', '++open_request_;', 'open_request_;'),
            ('session', 'request==open_request_', 'request!=open_request_'),
            ('session', 'current=openRequest(root)', 'current=unusedRequest(root)'),
        ],
        'replacement-during-upload': [
            ('session', 'before==project_', 'before!=project_'),
            ('session', 'project_->revision()!=revision', 'false'),
            ('session', 'revision=project_!=nullptr?project_->revision():0', 'revision=0'),
            (
                'session',
                'if(!current(answer))return;',
                'openWebCopy(answer.path,place,beforeAdoption);if(!current(answer))return;',
            ),
            ('native', '!projectFieldIs(f, "group", "webRequestProject", current)', 'false'),
        ],
        'structure-cardinality': [
            (
                'native',
                'QStringLiteral(".cif,.mcif,.edi")',
                'QStringLiteral(".cif,.edi")',
            ),
            (
                'structure',
                'ApplicationInfo.loadFormFiles(false)',
                'ApplicationInfo.loadFormFiles(true)',
            ),
            (
                'experiment',
                'ApplicationInfo.loadFormFiles(true)',
                'ApplicationInfo.loadFormFiles(false)',
            ),
        ],
    }
    for key, old, new in escapes[case]:
        assert old in text[key], 'each escape must reach the actual production request seam'
        damaged = {**text, key: text[key].replace(old, new)}
        assert violations(damaged, case), (
            'lost ownership, project binding or cardinality must red its gate: ' + old
        )
