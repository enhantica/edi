"""A quoted ? or . is text, a bare one is no value: one case for each way a file is read.

The expected outcome follows from CIF 1.1 and 2.0, from the engine's ADR-0106 and ADR-0108
(section 12), and from what the engine's dictionary says an item holds. None is read off edi.
Every item of a saved project is in the nightly tests/system/slow/test_quoted_marks_every_item.py.
"""

import warnings

import edi
import pytest

from tests.fixtures.quoted_marks import marks

LESSON = marks.ROOT / 'website/surfaces/docs/assets/lessons/lbco_hrpt_fitted.zip'


@pytest.fixture(autouse=True)
def quiet():
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        yield


@pytest.mark.parametrize(
    'item',
    [
        pytest.param('_cell.length_a', id='number'),
        pytest.param('_atom_site.fract_x', id='number-in-a-loop'),
        pytest.param('_instrument.setup_wavelength', id='number-that-may-be-unknown'),
        pytest.param('_fit_result_parameter.uncertainty', id='uncertainty'),
        pytest.param('_fit_result_bank.chi_square', id='number-that-is-only-kept'),
        pytest.param('_microstructure.size_gauss', id='number-of-an-optional-category'),
        pytest.param('_background_estimate.n_points', id='count'),
        pytest.param('_background_estimate.use_model', id='flag'),
        pytest.param('_atom_site.adp_type', id='choice-in-a-loop'),
        pytest.param('_background_estimate.method', id='choice'),
        pytest.param('_parent_space_group.child_transform_Pp_abc', id='transform'),
        pytest.param('_space_group_symop_magn_operation.xyz', id='operation'),
        pytest.param('_alias.parameter_unique_name', id='name-of-something-else'),
    ],
)
def test_quoted_mark_is_refused_as_a_value(item):
    marks.check_refused(item)


@pytest.mark.parametrize(
    'item', ['_parent_space_group.name_H-M_alt', '_parent_space_group.IT_number']
)
def test_quoted_mark_of_a_parent_stays_text(item):
    # Before: read as not given and left out by the save. After: kept as text (ADR-0016).
    marks.check_stays_text(item)


def test_quoted_mark_stays_text():
    marks.check_stays_text('_fit_result.message')


def test_quoted_mark_stays_a_name():
    marks.check_name('_atom_site.id')


def test_bare_mark_is_no_text():
    marks.check_bare('_space_group_magn.name_OG')


@pytest.mark.parametrize('mark', ['?', '.'], ids=['question', 'dot'])
def test_a_mark_typed_as_the_title_survives_a_save(mark, tmp_path):
    project = edi.Project.load(str(marks.SMALL))
    project.metadata.title = project.metadata.description = mark
    project.save_as(str(tmp_path / 'saved'))
    metadata = edi.Project.load(str(tmp_path / 'saved')).metadata
    assert (metadata.title, metadata.description) == (mark, mark), (
        'What the user typed must be read back as the same text'
    )


@pytest.mark.parametrize(
    ('item', 'spelling'),
    [
        ('_parent_space_group.transform_Pp_abc', 'single'),
        ('_parent_space_group.reference_setting', 'double'),
        ('_space_group_magn.number_OG', 'field'),
        ('_space_group_magn.name_UNI', 'dot'),
    ],
)
def test_import_keeps_a_quoted_mark_as_text_through_two_saves(item, spelling, tmp_path):
    marks.check_import_keeps(item, spelling, tmp_path)


def test_published_structure_with_a_mark_as_text_field_is_imported():
    marks.check_published('tests/fixtures/symmetry_mode_fitting/wish/fit/wish_parent.cif')


def test_released_lesson_project_with_a_quoted_mark_opens(tmp_path):
    project = edi.Project.load(str(LESSON))
    project.save_as(str(tmp_path / 'saved'))
    again = edi.Project.load(str(tmp_path / 'saved'))
    assert list(again.structures.names) == list(project.structures.names) == ['lbco'], (
        'The lesson project must keep its structure'
    )


@pytest.mark.parametrize(
    ('kind', 'item', 'spelling'),
    [
        ('structures', '_atom_site.adp_type', 'dot'),
        ('experiments', '_instrument.setup_wavelength', 'field'),
    ],
)
def test_refused_file_leaves_the_open_project_as_it_was(kind, item, spelling, tmp_path):
    marks.check_refused_file_changes_nothing(kind, item, spelling, tmp_path)
