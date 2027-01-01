"""Static app wiring checks retained while native app tests are disabled."""

import re
from pathlib import Path

import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import public_case_ids

ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / 'app'


def source(path):
    text = (APP / path).read_text()
    return re.sub(r'//[^\n]*|/\*.*?\*/', '', text, flags=re.DOTALL)


def test_each_pointer_click_is_emitted_after_a_checked_press():
    producers = {
        path.name: source(path.relative_to(APP)) for path in (APP / 'src').glob('assistant*.cpp')
    }
    cue = r'\bemit\s+(?:\w+[.>])?pointerPressed\s*\('
    owners = {name for name, body in producers.items() if re.search(cue, body)}
    assert owners == {'assistant_widget_input.cpp'}, (
        'All shown click cues must come from the component that observes target delivery'
    )
    phases = re.split(r'\bcase\s+Step::\w+\s*:', producers['assistant_widget_input.cpp'])
    checked_press = re.compile(
        r'if\s*\(\s*!mouse\(QEvent::MouseButtonPress,[^;{}]*?\)\s*\{[^{}]*\breturn\s*;\s*\}'
        r'\s*(?:if\s*\([^{};]*\)\s*return\s*;\s*)?\Z'
    )
    unchecked = [
        phase_number
        for phase_number, phase in enumerate(phases)
        for prefix in re.split(cue, phase)[:-1]
        if not checked_press.search(prefix)
    ]
    assert not unchecked, (
        'Each click cue requires a successful checked mouse press. '
        f'Cue phases without one: {unchecked}'
    )


def test_excluded_regions_are_in_the_basic_category_tier():
    text = source('src/category_list_model.cpp')
    assert re.search(r'QStringLiteral\("excluded_region"\)\s*,\s*\{\s*T::Basic\b', text), (
        'excluded regions must remain on the Experiment Basic tab'
    )
    page = source('qml/Pages/Experiment/ExperimentPage.qml')
    assert '"excluded_region": excludedRegionsContent' in page, (
        'the Basic category must retain its live excluded-regions editor'
    )


def test_cwl_width_row_combines_uvw_xyz_and_keeps_mixing_and_tof_separate():
    text = source('src/experiment_view_model.cpp')
    match = re.search(r'int peak_family\([^)]*\)\s*\{(.*?)\n\}', text, re.DOTALL)
    assert match, 'The layout gate must reach the ordinary instrument classifier'
    family = match.group(1)
    width = re.search(r'if\s*\(([^\n{};]+)\)\s*\{\s*return\s+1\s*;', family)
    assert width and all(
        f'starts("{prefix}")' in width.group(1) for prefix in ('broad_gauss_', 'broad_lorentz_')
    ), 'CW U V W X Y Z must share the instrument width row'
    assert 'mixing_' not in family and re.search(r'return\s+3\s*;\s*$', family), (
        'Mixing parameters must stay outside the instrument widths and TOF exponentials'
    )
    view = source('src/experiment_view_model.hpp')
    assert re.search(r'peakOther\(\) const \{ return peak_families_\[3\]; \}', view), (
        'The profile consumes the separate classifier family for mixing parameters'
    )
    peak = source('qml/Pages/Experiment/PeakGroup.qml')
    assert re.search(
        r'\bParameterGrid\s*\{[^{}]*'
        r'fields:\s*group\.experiment\s*\?\s*group\.experiment\.peakOther\s*:\s*null\s*'
        r'prefix:\s*"peak_profile"\s*[^{}]*\}',
        peak,
    ), 'Mixing must appear in its own profile grid'
    assert re.search(
        r'\bdelegate:\s*ParameterGrid\s*\{[^{}]*'
        r'fields:[^\n]*\[group\.experiment\.peakGaussian,[^\n]*\]\[index\][^\n]*\n'
        r'\s*prefix:\s*"instrument_profile"\s*'
        r'sharedColumns:\s*index\s*===\s*2\s*&&\s*fieldCount\s*>\s*6\s*\?\s*4\s*:\s*6\s*\}',
        peak,
    ), 'The width row must request six columns, with the wider TOF pulse row sized separately'


def test_profile_instrument_display_places_each_beams_widths_before_asymmetry():
    text = source('src/experiment_view_model.cpp')
    match = re.search(r'int peak_family\([^)]*\)\s*\{(.*?)\n\}', text, re.DOTALL)
    assert match, 'The layout gate must reach the ordinary instrument classifier'
    family = match.group(1)
    width = re.search(r'if\s*\(([^\n{};]+)\)\s*\{\s*return\s+1\s*;', family)
    assert width and all(
        f'starts("{prefix}")' in width.group(1) for prefix in ('broad_gauss_', 'broad_lorentz_')
    ), 'CW U V W X Y and TOF sigma and gamma belong to their respective width rows'
    exponentials = re.search(r'if\s*\(([^\n{};]+)\)\s*\{\s*return\s+0\s*;', family)
    assert exponentials and all(
        f'starts("{prefix}")' in exponentials.group(1) for prefix in ('rise_', 'decay_')
    ), 'The TOF rising and falling exponentials remain in a separate family'
    peak = source('qml/Pages/Experiment/PeakGroup.qml')
    assert re.search(
        r'\bRepeater\s*\{\s*model:\s*group\.experiment\s*\?\s*4\s*:\s*0\s*'
        r'delegate:\s*ParameterGrid\s*\{[^{}]*fields:[^\n]*'
        r'\[group\.experiment\.peakGaussian,\s*group\.experiment\.peakLorentzian,\s*'
        r'group\.experiment\.peakBackToBack,\s*group\.experiment\.peakAsymmetry\]\[index\]',
        peak,
    ), 'The Instrument gives the width, TOF pulse and asymmetry families separate grids in order'


@pytest.mark.parametrize(
    ('category', 'component', 'collection'),
    [('alias', 'AliasesGroup', 'aliases'), ('constraint', 'ConstraintsGroup', 'constraints')],
)
def test_analysis_groups_read_core_rows_without_preview_data(category, component, collection):
    page = source('qml/Pages/Analysis/AnalysisPage.qml')
    assert f'"{category}"' in page and component + ' {' in page, (
        'Analysis must attach each declared relation group to its category'
    )
    group = source(f'qml/Pages/Analysis/{component}.qml')
    assert f'analysis.{collection}' in group, (
        'a relation table must consume the live analysis model'
    )
    assert not re.search(r'\bmodel\s*:\s*\[', group), (
        'preview rows must not replace a shipped table model'
    )
    adapter = source('src/analysis_view_model.cpp')
    assert f'project_.{collection}' in adapter, (
        'the analysis row model must enumerate edi core declarations'
    )
    assert not re.search(r'rows\.append\(\s*\{\s*(?:nullptr|0)\s*,', adapter), (
        'sample rows must never be injected into shipped analysis models'
    )


def test_load_warnings_reach_the_app_message_model():
    session = source('src/session.cpp')
    assert re.search(r'edi::load_project\([^;]*warnings\.append', session, re.DOTALL), (
        'project loading must collect the core warning sink into app messages'
    )
    assert re.search(r'warnings_->setMessages\(warnings,\s*warningSources\)', session), (
        'the replacement project must publish collected warnings to the Messages model'
    )


@pytest.mark.live_examples('The release bundle and catalogue must exclude preview projects.')
def test_preview_projects_cannot_be_bundled_as_application_resources():
    for path in (ROOT / 'app').rglob('*'):
        if path.is_file() and path.suffix in {'.qml', '.qrc', '.cmake'}:
            assert 'constraint_samples' not in path.read_text(), (
                'temporary look-check projects must not enter shipped application resources'
            )
    cmake = (ROOT / 'app/CMakeLists.txt').read_text()
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    selected_ids = [row['id'] for row in registry if row.get('user-facing') is True]
    assert selected_ids == public_case_ids(), (
        'The collection catalogue retains the independent owner selection in order'
    )
    assert 'file(STRINGS ${_cli}/projects.yml' in cmake and 'user-facing:' in cmake, (
        'the app example selection must read the registry user-facing declarations'
    )
    assert 'edi_app_bundle_examples(${_cli} ${EDI_APP_EXAMPLE_IDS})' not in cmake, (
        'The downloaded example catalogue must not embed the selected project payloads'
    )
    assert 'qt_add_resources(edi_app_module "edi_example_metadata"' in cmake, (
        'The selected catalogue retains application metadata for the downloaded examples'
    )
    assert not any(re.search(r'(?i)(?:look|preview|demo)', case) for case in selected_ids), (
        'look-check and preview projects must not enter the shipped example catalogue'
    )
    assert 'constraint_samples' not in cmake, (
        'the application packaging list must exclude the temporary relation samples'
    )


@pytest.mark.parametrize('component', ['AliasesGroup', 'ConstraintsGroup'])
def test_relation_tables_expose_live_append_duplicate_and_remove_actions(component):
    group = source(f'qml/Pages/Analysis/{component}.qml')
    # A new constraint waits in the table, and a duplicate asks before it changes a value.
    actions = (
        ('append', 'duplicate', 'remove')
        if component == 'AliasesGroup'
        else ('add', 'duplicateRow', 'remove')
    )
    for action in actions:
        assert re.search(r'onClicked\s*:[^\n]*\.' + action + r'\(', group), (
            'each relation table action must call its live model operation'
        )
    add = 'Add alias' if component == 'AliasesGroup' else 'Add constraint'
    assert f'qsTr("{add}")' in group and 'Duplicate selected' in group, (
        'relation editing must expose both requested footer actions'
    )
    if component == 'AliasesGroup':
        assert 'ComboBox' in group, 'alias rows must provide a suitable-parameter combobox'
    else:
        enable = re.search(
            r'objectName: `constraint\.enabled\.[^`]*`(?:(?!objectName:).)*?onClicked:\s*'
            r'group\.constraints\.switchRow\(row\.index, !row\.model\.enabled\)',
            group,
            re.DOTALL,
        )
        assert enable, 'constraint rows must expose a live enable action'
        assert re.search(
            r'target: group\.constraints\s*function onRefused\(reason\)\s*\{'
            r'\s*Session\.reportRefusal\(reason\);',
            group,
        ), 'a refused enable action must say why it was refused'
        notes = source('qml/Components/EntryNotes.qml')
        assert re.search(r'function add\(\)\s*\{[^}]*entries\.addRow\(\)', notes), (
            'Add must make its waiting row in the live model'
        )
        assert '.remove(' not in group[: enable.end()] and '.remove(' in group[enable.end() :], (
            'the enable action must appear before the remove action in each constraint row'
        )


def test_linked_structures_are_explicitly_moved_to_the_end_of_presentation_order():
    """Linked structures follow dictionary order within the crystal groups (ADR-0118)."""
    text = source('src/category_list_model.cpp')
    body = text.split('presentation_order(', 1)[1].split(
        'CategoryListModel::CategoryListModel', 1
    )[0]
    assert 'std::stable_sort' in body, (
        'Category presentation preserves declaration order when dictionary numbers tie'
    )
    assert re.search(r'return\s+sidebar_order\(a->id\)\s*<\s*sidebar_order\(b->id\)', body), (
        'The stable presentation sort uses the common sidebar order for every group'
    )
    order = text.split('sidebar_order(', 1)[1].split('presentation_order(', 1)[0]
    assert re.search(
        r'\[\s*(\w+)\s*,\s*(\w+)\s*\]\s*=\s*edi::category_order\(id\);\s*'
        r'return\s*\{\s*0\s*,\s*\1\s*,\s*\2\s*\};',
        order,
    ), 'Crystal groups sort first and retain the dictionary order and declaration tie-breaker'
    assert '"linked_structure"' not in order + body, (
        'Linked structures have no separate ordering rule outside the dictionary'
    )


def assert_shared_preview_route(apply_edit, write_edit):
    before_write, recorded_write, after_write = apply_edit.partition(
        'EditOutcome result = writeEdit(change, structural, false);'
    )
    assert (
        recorded_write
        and before_write.count('{') == before_write.count('}')
        and before_write.rstrip().endswith(';')
    ), 'The ordinary recorded edit must unconditionally capture its shared writer result'
    assert re.findall(r'\breturn\b\s*([^;]*);', before_write) == [
        'writeEdit(change, structural, restoring)',
        'writeEdit(change, structural, false)',
        'writeEdit(change, false, false)',
    ] and not re.search(r'\b(?:goto|throw)\b', before_write), (
        'Restores, view and empty edits, nested edits, and continuing drags must forward the '
        'same typed change to the shared writer before leaving applyEdit'
    )
    assert re.findall(r'\breturn\b\s*([^;]*);', after_write) == [
        'result',
        'result',
    ] and after_write.rstrip().endswith('return result;'), (
        'The recorded path must return the outcome of the shared writer on every exit'
    )

    publication = re.search(
        r'\btry\s*\{\s*'
        r'if\s*\(!applying_view_ && !applying_setting_\)\s*noteShownBeforeEdit\(\);\s*'
        # Values read before the edit; one is an empty map, so their text may hold braces.
        r'(?:const\s+[^;]+;\s*)*'
        # A project not calculated yet is copied first, for an edit whose calculation is refused.
        r'if\s*\(!calculated_once_ && !uncalculated_ && !applying_view_\)\s*'
        r'uncalculated_ = std::make_unique<edi::Project>\(\*project_\);\s*'
        r'if\s*\(restores\)\s*preview_->restore\(change, applied, applied_result\);\s*'
        r'else\s*preview_->apply\(change, applied, applied_result\);',
        write_edit,
    )
    assert publication, (
        'The shared writer must pass the same typed change and both receipts to preview '
        'for ordinary edits and restores'
    )
    before_preview = write_edit[: publication.start()]
    refusals = re.sub(r'refuse\(runningFitRefusal\(\)\)', 'refuse(fit)', before_preview)
    guards = ' '.join(refusals.split())
    assert (
        before_preview.count('{') == before_preview.count('}')
        and before_preview.rstrip().endswith(';')
        and re.findall(r'\breturn\b\s*([^;]*);', refusals)
        == [
            'result',  # Inside the refusal callback.
            'refuse(held)',
            'refuse(fit)',
            'refuse(critical)',
            'refuse(pending)',
            'refuse(full)',
        ]
        and all(
            guard in guards
            for guard in (
                'if (fit_ != nullptr && fit_->running() && !scan_projection) return refuse(fit);',
                '!critical.isEmpty()) return refuse(critical);',
                '!locating_missing_ && !pending.isEmpty()) return refuse(pending);',
                '!full.isEmpty()) return refuse(full);',
                (
                    'if (!restoring) if (const QString held = holdForShownFit(change); '
                    '!held.isEmpty()) return refuse(held);'
                ),
            )
        )
        and not re.search(r'\b(?:goto|throw)\b', before_preview)
    ), (
        'The writer checks shown-fit admission before the running stage can mask its refusal, '
        'then checks the ordinary guards before forwarding the same edit to preview'
    )


def test_alias_picker_uses_core_candidates_and_the_closed_edit_door():
    text = source('src/analysis_view_model.cpp')
    assert 'named_parameters(' in text, (
        'the alias picker must enumerate core-owned suitable parameter identities'
    )
    assert re.search(r'editor_\.apply_relation_(?:edit|control)\(\s*edi::Edit::', text), (
        'relation edits must enter the shared relation door for publication and undo'
    )
    # The widget-aware route adds input identity; both typed routes retain the
    # same recorded-edit and preview publisher (the relation Undo contract).
    relations = text.split('AliasListModel::AliasListModel', 1)[1].split(
        'FitStartListModel::FitStartListModel', 1
    )[0]
    edits = re.findall(r'edi::Edit::\w+\(', relations)
    routed = re.findall(
        r'editor_\.apply_relation_(?:edit|control)\(\s*edi::Edit::\w+\(', relations
    )
    assert edits and len(routed) == len(edits), (
        'every relation edit must enter the typed relation route without a direct-write escape'
    )
    project = source('src/project_view_model.cpp')

    def body(name):
        matches = re.findall(
            r'ProjectViewModel::' + name + r'\([^)]*\)\s*{(.*?)\n}', project, re.DOTALL
        )
        assert len(matches) == 1, (
            f'The closed relation route requires one inspectable {name} implementation'
        )
        return matches[0]

    for name in ('apply_relation_edit', 'apply_relation_control'):
        assert 'applyRecordedEdit(change, true)' in body(name), (
            'Each typed relation route must record Undo through the common structural edit door'
        )
    assert 'return apply_relation_edit(change)' in body('apply_relation_control'), (
        'A relation control without native widget input retains the ordinary typed relation route'
    )
    assert 'editor_.append_constraint(project_, std::move(row), action)' in relations, (
        'Complete constraint rows retain the typed editor entry '
        'rather than direct collection writes'
    )
    append = body('append_constraint')
    appends = re.findall(r'edi::Edit::constraint_append\(', append)
    recorded_appends = re.findall(
        r'applyRecordedEdit\(edi::Edit::constraint_append\([^;]*\),\s*true\)', append
    )
    assert appends and len(recorded_appends) == len(appends), (
        'Both native-widget and manual complete-constraint commits record structural Undo'
    )
    assert 'applyEdit(change, structural)' in body('applyRecordedEdit'), (
        'Recorded relation changes retain the same common edit execution path'
    )
    assert 'applyEdit(change, structural)' in body('apply'), (
        'Ordinary edits and recorded relations converge on the same edit execution path'
    )
    assert_shared_preview_route(body('applyEdit'), body('writeEdit'))
    constraints = source('qml/Pages/Analysis/ConstraintsGroup.qml')
    assert re.search(
        r'columnKinds:\s*\["index",\s*"name",\s*"name",\s*"control",\s*"control"\]',
        constraints,
    ), 'The constraint ID and expression use the name sizing columns'
    assert re.search(
        r'columnTexts:\s*\[[^\]]*\{\s*"role":\s*"expression",\s*"edited":\s*true\s*\}',
        constraints,
    ), 'Expression column sizing uses the edited model text'


def test_analysis_text_uses_the_saved_core_block_and_invalidates_after_edits():
    analysis = source('src/analysis_view_model.cpp')
    assert re.search(r'BlockText\([^;]*saved\("analysis/analysis\.edi"\)', analysis), (
        'the Analysis Text tab must read the canonical saved analysis block'
    )
    project = source('src/project_view_model.cpp')
    saved = re.search(
        r'ProjectViewModel::savedFiles\(\)\s+const\s*\{(.*?)\n\}', project, re.DOTALL
    )
    assert saved, 'the shared Text snapshot provider must remain inspectable'
    assert re.search(r'edi::project_edi_files\(\s*\*project_\s*\)', saved.group(1)) and (
        'scanTemplateOrModel' not in saved.group(1)
    ), (
        'ADR-0015 makes Text use the shown model, including selected scan values; '
        'the save routes still write the scan template or ordinary project'
    )
    session = source('src/session.cpp')
    staged = re.search(r'bool Session::stageCopy\([^)]*\)\s*{(.*?)\n}', session, re.DOTALL)
    assert staged, 'The staged project Save boundary remains inspectable'
    planning = re.search(r'Session::beginSave\(.*?\n\}', session, re.DOTALL)
    assert planning, 'The operation captures its canonical model before planning and writing'
    assert (
        'operation.snapshot = std::make_shared<const edi::Project>(project_->savedModel())'
        in planning.group(0)
    ), 'Each save operation freezes the canonical scan template or ordinary model at its start'
    assert 'std::make_shared<edi::Project>(*operation.snapshot)' in staged.group(1), (
        'A staged save writes its own frozen canonical snapshot without rereading live state'
    )
    body = staged.group(1)
    assert body.count('edi::save_project_as(') == 1 and (
        'edi::save_project_as(*copy, staged.folder.toStdString(), migratedResults)' in body
    ), 'The frozen snapshot reaches the shared writer exactly once with its migration receipt'
    assert (
        'if (!migratedResults.empty() && !sameInputs(operation))' in body
        and 'for (const auto& file : migratedResults)' in body
        and 'carriedBytesDiffer(operation.inputs, staged.folder, written)' in body
    ), 'Staging rechecks the frozen inputs and validates carried bytes against the exact writes'
    assert re.search(
        r'savedModel\(\) const { return scan_template_ \? \*scan_template_ : \*project_; }',
        source('src/project_view_model.hpp'),
    ), 'The operation snapshot selects the scan template or ordinary model'
    assert re.search(r'for \(const auto& \[path, body\] : savedFiles\(\)\)', project), (
        'each text block must come from the shared saved-file snapshot'
    )
    assert 'analysis_->text()->invalidate()' in project, (
        'editing a relation must invalidate shown analysis text instead of displaying stale loops'
    )
