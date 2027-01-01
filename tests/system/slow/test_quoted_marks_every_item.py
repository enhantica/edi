"""Every item of a saved project, and every file we found, with a quoted or bare ? and .

A pull request runs one case for each way of reading (tests/system/py/test_quoted_marks.py).
"""

import warnings

import pytest

from tests.fixtures.quoted_marks import marks

KEPT = (
    '_parent_space_group.transform_Pp_abc',
    '_parent_space_group.reference_setting',
    '_space_group_magn.number_OG',
    '_space_group_magn.name_UNI',
)
# The released structures with a quoted mark or an empty text field, searched in 26.20, 26.20.2,
# 26.21 and the example collection. No released project but one lesson's holds any.
PUBLISHED = (
    'tests/fixtures/magnetic_pnma/cosio/cosio1.mcif',
    'tests/fixtures/magnetic_k_set/published_same_star/parents/honio3.mcif',
    'tests/fixtures/published_cif/1000003.cif',
    'tests/fixtures/symmetry_mode_fitting/wish/fit/wish_parent.cif',
    'tests/fixtures/symmetry_mode_fitting/wish/fixed/wish_parent.cif',
)


@pytest.fixture(autouse=True)
def quiet():
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        yield


def items(*kinds, but=None):
    later = marks.LATER[but] if but else ()
    return [
        each['item'] for each in marks.ITEMS if each['kind'] in kinds and each['item'] not in later
    ]


@pytest.mark.parametrize('item', items('value', but='taken_as_given'))
def test_quoted_mark_is_refused_as_a_value(item):
    marks.check_refused(item)


@pytest.mark.parametrize('item', items('not given'))
def test_quoted_mark_an_older_version_saved_is_not_given(item):
    marks.check_not_given(item)


@pytest.mark.parametrize('item', items('text', but='text_changes_its_quotes'))
def test_quoted_mark_stays_text(item):
    marks.check_stays_text(item)


@pytest.mark.parametrize('item', items('name', but='taken_as_given'))
def test_quoted_mark_stays_a_name_or_is_refused(item):
    marks.check_name(item)


@pytest.mark.parametrize(
    'item', items('value', 'text', 'name', 'not given', but='bare_mark_saved_as_text')
)
def test_bare_mark_never_becomes_text(item):
    marks.check_bare(item)


@pytest.mark.parametrize('spelling', marks.QUOTED)
@pytest.mark.parametrize('item', KEPT)
def test_import_keeps_a_quoted_mark_as_text_through_two_saves(item, spelling, tmp_path):
    marks.check_import_keeps(item, spelling, tmp_path)


@pytest.mark.parametrize('item', KEPT)
def test_import_takes_a_bare_mark_as_no_value(item, tmp_path):
    for folder, mark in marks.BARE.items():
        file = marks.save_with_import(marks.magnetic_cif(item, mark), tmp_path / folder)
        assert not any(marks.is_quoted(token) for token in marks.saved_tokens(file, item)), (
            f'A bare mark of {item} must not be saved as text'
        )


@pytest.mark.parametrize('name', PUBLISHED)
def test_published_structure_with_quoted_marks_is_imported(name):
    marks.check_published(name)


@pytest.mark.parametrize('spelling', marks.QUOTED)
@pytest.mark.parametrize(
    ('kind', 'item'),
    [
        ('structures', '_cell.length_b'),
        ('structures', '_atom_site.fract_y'),
        ('structures', '_atom_site.adp_type'),
        ('experiments', '_instrument.setup_wavelength'),
        ('experiments', '_background.intensity'),
        ('experiments', '_background_estimate.method'),
    ],
)
def test_refused_file_leaves_the_open_project_as_it_was(kind, item, spelling, tmp_path):
    marks.check_refused_file_changes_nothing(kind, item, spelling, tmp_path)
