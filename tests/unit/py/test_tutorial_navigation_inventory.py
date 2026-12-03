"""Physical module ownership retains every declared native field-row assertion."""

from collections import Counter

from tests.system.py import test_tutorial_ferrite_fields as ferrite
from tests.system.py import test_tutorial_navigation as navigation
from tests.system.py import test_tutorial_ncaf_fields as ncaf


def test_file_backed_lesson_enters_the_project_from_home():
    lesson = next(entry for entry in navigation.LESSONS if entry['id'] == 'lesson-1.1')
    assert [(card['page'], card['target']) for card in lesson['steps'][:2]] == [
        ('home', 'home.start'),
        ('project', 'examples.search'),
    ], 'The built-in lesson starts on Home before it explains the example search on Project'
    assert 'field_has_an_explicit_group_and_tab_predecessor:lesson-1.1-1' in navigation.CASES, (
        'The file-backed Home Start card enters the original native control census'
    )


def test_analysis_context_modules_preserve_every_original_native_row_once():
    owners = navigation.CASES + ncaf.CASES + ferrite.CASES
    assert Counter(owners) == Counter(navigation.ALL_CASES), (
        'Separating shared scientific project setup preserves every original native row '
        'exactly once, including creation and download contexts in their original owner'
    )
    for module, lesson in (
        (ncaf, 'pd-neut-tof_ncaf-wish'),
        (ferrite, 'pd-neut-tof_ferrite-austenite-beer'),
    ):
        assert module.CASES and all(
            navigation.analysis_field_case(case, lesson) for case in module.CASES
        ), 'Each shared scientific project owns only its declared Analysis field context'
        assert sorted(module.CASES, key=lambda case: case.partition(':')[0]) == module.CASES, (
            'Each real native actor still receives Qt function and original data-row order'
        )
