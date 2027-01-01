"""Files with a quoted ? or . : what an import keeps, what opens, what a refused one leaves."""

import re
import warnings

import edi
import gemmi
import pytest

from tests.fixtures.quoted_marks.marks import (
    BARE,
    QUOTED,
    REFUSALS,
    ROOT,
    saved_tokens,
    with_token,
)

COSIO = ROOT / 'tests/fixtures/magnetic_pnma/cosio/cosio1.mcif'
KEPT = (
    '_parent_space_group.transform_Pp_abc',
    '_parent_space_group.reference_setting',
    '_space_group_magn.number_OG',
    '_space_group_magn.name_UNI',
)
# The released files that hold a quoted mark or an empty text field, searched in 26.20, 26.20.2,
# 26.21 and the example collection: these published structures, one lesson project and no other.
PUBLISHED = (
    'tests/fixtures/magnetic_pnma/cosio/cosio1.mcif',
    'tests/fixtures/magnetic_k_set/published_same_star/parents/honio3.mcif',
    'tests/fixtures/published_cif/1000003.cif',
    'tests/fixtures/symmetry_mode_fitting/wish/fit/wish_parent.cif',
    'tests/fixtures/symmetry_mode_fitting/wish/fixed/wish_parent.cif',
)
LESSON = ROOT / 'website/surfaces/docs/assets/lessons/lbco_hrpt_fitted.zip'
SMALL = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'


@pytest.fixture(autouse=True)
def quiet():
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        yield


def save_with_import(cif, folder):
    """Import a structure beside a project's own and save; return the new structure's file."""
    project = edi.Project.load(str(SMALL))
    project.structures.add_from_cif_str(cif)
    project.save_as(str(folder))
    own = {path.name for path in (SMALL / 'structures').glob('*.edi')}
    (file,) = (path for path in (folder / 'structures').glob('*.edi') if path.name not in own)
    return file


def files_of(folder):
    """Return every saved byte but the time of the save."""
    return {
        str(path.relative_to(folder)): re.sub(
            rb'(?m)^(_metadata\.(?:last_modified|created)\s).*$', rb'\1', path.read_bytes()
        )
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


def magnetic_cif(item, token):
    """Return the published CoSiO structure with one of its magnetic items given as `token`."""
    text = COSIO.read_text()
    if item in text:
        return with_token(text, item, token)
    line = '_space_group_magn.number_BNS 62.441\n'
    assert text.count(line) == 1, 'The published CoSiO file gives one BNS number'
    return text.replace(line, f'{line}{item} {token}\n')


@pytest.mark.parametrize('spelling', QUOTED)
@pytest.mark.parametrize('item', KEPT)
def test_import_keeps_a_quoted_mark_as_text_through_two_saves(item, spelling, tmp_path):
    token, text = QUOTED[spelling]
    first, second = tmp_path / 'first', tmp_path / 'second'
    structure = save_with_import(magnetic_cif(item, token), first)
    assert saved_tokens(structure, item) in ([f"'{text}'"], [f'"{text}"']), (
        f'The save must write the text {text} of {item} in quotes'
    )
    edi.Project.load(str(first)).save_as(str(second))
    assert files_of(second)[f'structures/{structure.name}'] == structure.read_bytes(), (
        'A save after opening the saved project must write the same bytes'
    )


@pytest.mark.parametrize('item', KEPT)
def test_import_takes_a_bare_mark_as_no_value(item, tmp_path):
    written = []
    for folder, token in BARE.items():
        written += saved_tokens(
            save_with_import(magnetic_cif(item, token), tmp_path / folder), item
        )
    assert not {'?', '.'} & {token.strip('\'"') for token in written if token[0] in '\'"'}, (
        f'A bare mark of {item} must not be saved as text'
    )


@pytest.mark.parametrize('name', PUBLISHED)
def test_published_structure_with_quoted_marks_is_imported(name):
    document = gemmi.cif.read_file(str(ROOT / name))
    blocks = [block for block in document if block.find_values('_atom_site_label')]
    if len(blocks) > 1:  # the WISH parents, of which the second has the group's standard setting
        block = blocks[1]
        structure = edi.StructureFactory.from_cif_str(block.as_string())
    else:
        (block,) = blocks
        structure = edi.StructureFactory.from_cif_path(str(ROOT / name))
    sites = [gemmi.cif.as_string(label) for label in block.find_values('_atom_site_label')]
    assert list(structure.atom_sites.names) == sites, 'The import must hold the sites gemmi reads'


def test_released_lesson_project_with_a_quoted_mark_opens(tmp_path):
    project = edi.Project.load(str(LESSON))
    project.save_as(str(tmp_path / 'saved'))
    again = edi.Project.load(str(tmp_path / 'saved'))
    assert list(again.structures.names) == list(project.structures.names) == ['lbco'], (
        'The lesson project must keep its structure'
    )


@pytest.mark.parametrize('spelling', QUOTED)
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
    project = edi.Project.load(str(SMALL))
    project.save_as(str(tmp_path / 'before'))
    (file,) = (SMALL / kind).glob('*.edi')
    text = re.sub(r'(?m)^data_\S+', 'data_another', file.read_text(), count=1)
    if item not in text:
        text += f'\n{item} snip\n'
    given = tmp_path / 'another.edi'
    given.write_text(with_token(text, item, QUOTED[spelling][0]))
    names = [list(project.structures.names), list(project.experiments.names)]
    with pytest.raises(REFUSALS):
        getattr(project, kind).add_from_edi_path(str(given))
    assert [list(project.structures.names), list(project.experiments.names)] == names, (
        'A refused file must add no block'
    )
    project.save_as(str(tmp_path / 'after'))
    assert files_of(tmp_path / 'after') == files_of(tmp_path / 'before'), (
        'A save after a refused file must write the project as it was'
    )
