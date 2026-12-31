"""Every public operation has an explicit owner domain in the escape inventory."""

import json
import re
from collections import Counter
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
CENSUS = json.loads((ROOT / 'tests/fixtures/operation_boundaries/entry_points.json').read_text())


@pytest.mark.parametrize('name', sorted(CENSUS['classes']))
def test_public_entries_cannot_appear_outside_the_ownership_inventory(name):
    group = CENSUS['classes'][name]
    source = (ROOT / group['header']).read_text().split('class ' + name + ' :', 1)[1]
    actual = Counter(re.findall(r'Q_INVOKABLE\s+(?:[\w:<>,*&]+\s+)+(\w+)\s*\(', source))
    assert actual == Counter({
        entry: row['overloads'] for entry, row in group['entries'].items()
    }), 'Every public entry and same-name overload requires an explicit ownership disposition'
    if name == 'Session':
        assert re.search(r'Q_INVOKABLE\s+ShownLabel\s+labelForms\s*\(', source), (
            'The label query exposes the typed display forms to QML'
        )
    if name == 'ProjectViewModel':
        assert re.search(
            r'Q_PROPERTY\(QStringList scanColumns READ scanColumns NOTIFY ', source
        ), 'The scan column headings are a read-only QML property'
        assert re.search(r'\bbool takesChanges\(\) \{ return !heldForShownFit\(\); \}', source), (
            'The page question only asks the shown-fit admission, which also announces the refusal'
        )
        for callback, disposition in group['backend_callbacks'].items():
            assert re.search(rf'^\s*void {callback}\([^;\n]*\);', source, re.MULTILINE), (
                'A backend callback remains a native-only lifecycle entry: ' + callback
            )
            assert disposition['domain'] and (ROOT / disposition['proof']).is_file(), (
                'Each native callback names its lifecycle owner and behavioral proof'
            )
        private = source.split('private:', 1)[1]
        for helper in ('declareDataFolder', 'wavelengthRefusal'):
            assert re.search(rf'\b{helper}\s*\(', private), (
                f'{helper} stays private behind the tracked public edit routes'
            )
    for entry in group['entries'].values():
        assert entry['domain'], 'An enumerated public entry must name its ownership domain'
        if entry['proof']:
            assert (ROOT / entry['proof']).is_file(), (
                'Each behavioral proof pointer must resolve to a committed gate family'
            )
        else:
            assert entry['domain'] == 'read-only query', (
                'Only explicitly classified read-only queries have no behavioral actor pointer'
            )


@pytest.mark.parametrize('name', sorted(CENSUS['classes']))
def test_writable_properties_cannot_bypass_the_ownership_inventory(name):
    group = CENSUS['classes'][name]
    source = (ROOT / group['header']).read_text().split('class ' + name + ' :', 1)[1]
    actual = Counter(re.findall(r'Q_PROPERTY\([^)]*\bWRITE\s+(\w+)', source))
    assert actual == Counter({
        entry: row['bindings'] for entry, row in group['property_writers'].items()
    }), 'Every writable Qt property requires an explicit ownership disposition'
    for row in group['property_writers'].values():
        assert row['domain'] and (ROOT / row['proof']).is_file(), (
            'A writable property names its boundary family and resolves its gate pointer'
        )


# The ownership domains include read jobs, transient window state and consent
# plumbing. Classify them separately so a new writer needs a shown-fit decision.
PROJECT_WINDOW_OR_READ_WORK = frozenset([
    # Takes a message about a text away; the project stays as it is.
    'dropTextRefusal',
    # Empties the last refusal's message; nothing of the project is written.
    'forgetLastError',
    'countFilePatterns',
    'checkFilesTogether',
    'listDatasetFolder',
    'cancelDataLoad',
    'setScanViewShown',
    'setExperimentListShown',
    'watchExperimentRow',
    'setNewExperimentType',
    # Create experiment's dialog collects beside the project until Create.
    'openNewExperiment',
    'cancelNewExperiment',
    'previewSeriesGroups',
    'clearKMarks',
    'removeKMark',
    'toggleKMarkAt',
    'setKSearchActive',
    'showKRoles',
    'cancelMagneticAdd',
    'planInstrumentLoad',
    'selectExperimentGroup',
    'readDownloads',
    'forgetReadDownloads',
    'setDataJoin',
    'cancelFilePatterns',
    'holdRefusals',
    'releaseRefusals',
    'refuseStartedLoadInWindow',
    'takesChanges',
    'noteDownloaded',
    'forgetReplacing',
    'whenTextSettled',
    'discardUnappliedFit',
    'setAdjusting',
    'setAskDataLoadOptions',
    'setColourScheme',
    'setCurrentExperimentIndex',
    'setCurrentStructureIndex',
    'setCurrentBank',
    'setIncludeDataOnSave',
    'setMapDirection',
    'setStackedSpacing',
])

# A write can be delegated after a consent or a read. The check is on the
# initiating route, because a late rejection can be hidden behind its own work.
PROJECT_PREFLIGHT = {
    'estimateBackground': ('estimateBackgroundFor', 'estimate_background'),
    'removeExperiment': ('agreedOneWay', 'asksOneWay'),
    'removeExperimentGroup': ('agreedOneWay', 'asksOneWay'),
    'removeDataset': ('agreedOneWay', 'asksOneWay'),
    'applyDataLoad': ('applyDataLoad', 'proceedDataLoad'),
    'applyDataLoadDefaults': ('applyDataLoad', 'proceedDataLoad'),
    'addMagneticCandidates': ('addMagneticCandidates', 'prepareMagneticAdd'),
    'startMagneticAdd': ('startMagneticAdd', 'snapshot_for_work'),
    'downloadCollectionData': ('downloadCollectionData', 'fetchCollectionData'),
    **{
        name: (name, None)
        for name in [
            'loadFirstPattern',
            'loadStructure',
            'loadExperiments',
            'loadExperimentWithStructures',
            'loadData',
            'loadDataInto',
            'loadDatasets',
            'loadDataIntoNewExperiment',
            'locateDataFolder',
            'locateDataFile',
            'createStructure',
            'duplicateStructure',
            'createExperiment',
            'duplicateExperiment',
            'useAsTemplate',
            'loadSeriesOfJointFits',
            'loadInstrumentBanks',
            'loadDataStored',
        ]
    },
    'loadStructures': ('loadStructure', None),
    'createNewExperiment': ('createNewExperiment', 'creating = true'),
    'applyText': ('applyTextRefusal', 'savedFile'),
}

# Synchronous typed edits go through the ordinary Project writer. History
# takeover and an answer to a previously owned question have separate owners.
PROJECT_TYPED_EDITS = frozenset([
    'setParametersShared',
    'setParametersFree',
    'namePointsByPosition',
    'nameTermsByOrder',
    'removeStructure',
    'setExperimentType',
    'setDataFolder',
    'setScanFilePattern',
    'setScanReverse',
    'setScanBankPattern',
    'setPhaseRatiosShared',
    'setSameForAllExperiments',
    'setSameForAll',
    'setAuthors',
    'setDescription',
    'setName',
    'setPatternDSpacing',
    'setSuRule',
    'setTitle',
    'setEvolutionErrorBars',
    'setEvolutionRangeWithSu',
    'setPatternXAxis',
])
PROJECT_HISTORY_OR_ANSWER = frozenset([
    'undo',
    'redo',
    'applyUnappliedFit',
    'answerOneWay',
    'askReplacing',
])


def test_project_entry_census_requires_a_shown_fit_disposition():
    project = CENSUS['classes']['ProjectViewModel']
    entries = {
        name
        for name, row in project['entries'].items()
        if row['domain'] not in {'read-only query', 'query-generation'}
    } | project['property_writers'].keys()
    dispositions = Counter(
        name
        for group in (
            PROJECT_WINDOW_OR_READ_WORK,
            PROJECT_PREFLIGHT,
            PROJECT_TYPED_EDITS,
            PROJECT_HISTORY_OR_ANSWER,
        )
        for name in group
    )
    assert dispositions == Counter(entries), (
        'Each public project entry that can do work needs one shown-fit disposition '
        f'(missing {entries - dispositions.keys()}, extra {dispositions.keys() - entries})'
    )


def _project_method_bodies():
    project = ''.join(
        (ROOT / 'app/src' / name).read_text()
        for name in ('project_view_model.cpp', 'new_experiment.cpp')
    )
    tokens = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"', '', project, flags=re.DOTALL)
    bodies = {}
    headers = r'^.*?\bProjectViewModel::(\w+)\([^;{}]*?\)\s*(?:const\s*)?(?:noexcept\s*)?\{'
    braces = re.compile(r'[{}]')
    for header in re.finditer(headers, tokens, re.MULTILINE):
        depth = 1
        for brace in braces.finditer(tokens, header.end()):
            depth += 1 if brace[0] == '{' else -1
            if not depth:
                bodies.setdefault(header[1], []).append(tokens[header.end() : brace.start()])
                break
    return bodies


def test_project_preparations_have_a_visible_shown_fit_refusal_before_work():
    bodies = _project_method_bodies()
    # A held load names its refusal beside the question, and Create in its own dialog.
    admission = re.compile(
        r'\b(?:heldForShownFit|holdForShownFit|userEditRefusal)\s*\('
        r'|\buserEditsShownFit\(\)\)\s*\{\s*announceRefusal\('
        r'|\buserEditsShownFit\(\)\s*\?\s*shownFitEditRefusal\(\).*?\brefuseNew\(refusal\)',
        re.DOTALL,
    )
    missing = []
    for entry, (route, work) in PROJECT_PREFLIGHT.items():
        # When a public overload delegates, the non-delegating body owns the work.
        candidates = [
            body
            for body in bodies.get(route, ())
            if not re.fullmatch(r'\s*return\s+' + route + r'\([^;]*;\s*', body)
        ]
        if not candidates or any(
            not admission.search(body.split(work, 1)[0] if work else body) for body in candidates
        ):
            missing.append(entry)
    assert not missing, (
        'A write preparation must reach shown-fit admission before work or asking the user: '
        + ', '.join(missing)
    )
    for entry, writer in {
        'removeExperiment': 'eraseExperiment',
        'removeExperimentGroup': 'removeExperimentBlocks',
        'removeDataset': 'removeExperimentBlocks',
    }.items():
        assert any(
            re.search(r'if\s*\(mayRemove\(.*?\)\)\s*' + writer + r'\(', body, re.DOTALL)
            for body in bodies.get(entry, ())
        ), f'{entry} must ask the removal owner before it calls its writer'
    assert any('return agreedOneWay(' in body for body in bodies.get('mayRemove', ())), (
        'Removal of measured data must ask through the shared refusal and consent boundary'
    )


def test_synchronous_public_edits_reach_an_announcing_project_writer():
    bodies = _project_method_bodies()
    calls = {
        name: set(re.findall(r'\b(\w+)\s*\(', ' '.join(methods)))
        for name, methods in bodies.items()
    }

    def reaches(start, targets):
        pending = [start]
        seen = set()
        while pending:
            name = pending.pop()
            if name in targets:
                return True
            if name not in seen:
                seen.add(name)
                pending.extend(calls.get(name, set()) & bodies.keys() - seen)
        return False

    writers = {'writeEdit', 'write_report_settings'}
    missing = {name for name in PROJECT_TYPED_EDITS if not reaches(name, writers)}
    assert not missing, 'Public typed edits must reach a Project-owned writer: ' + ', '.join(
        sorted(missing)
    )
    for writer in writers:
        assert reaches(writer, {'holdForShownFit'}) and reaches(
            'holdForShownFit', {'announceRefusal'}
        ), f'{writer} must use the Project admission decision that presents the shown-fit refusal'
