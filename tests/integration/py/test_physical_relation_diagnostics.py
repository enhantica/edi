"""ADR-0078 physical relation refusal retains the consumer diagnostic channel.

Inputs and invalid values come from the declared physical intervals and affine
relations, not engine output. The intermediate changes before the later failing
relation, so refusal must preserve both dependent values.
"""

import edi
import pytest

from tests.fixtures.xray_doublet import trial_domains

FAMILIES = ('ratio', 'second-line', 'polarization', 'monochromator', 'march-fraction')


def _parameters(project, family):
    bank = project.experiments['bank']
    field = trial_domains.CASES[family][0].split('.')[-1]
    target = (
        bank.preferred_orientation['phase'].march_random_fract
        if family == 'march-fraction'
        else getattr(bank.instrument, field)
    )
    return (
        project.structures['phase'].atom_sites['X'].fract_x,
        bank.instrument.calib_twotheta_offset,
        target,
    )


@pytest.mark.parametrize('family', FAMILIES)
@pytest.mark.parametrize('entrance', ['edit', 'calculate', 'load'])
def test_physical_relation_refusal_keeps_domain_diagnostics(tmp_path, family, entrance):
    root = trial_domains.write(tmp_path / 'input', family, source_kind='chain')
    project = edi.Project.load(root)
    project.analysis.calculate()
    parameters = _parameters(project, family)
    before = tuple(p.value for p in parameters)
    files = {p.relative_to(root): p.read_bytes() for p in root.rglob('*.edi')}
    if entrance == 'load':
        source = root / 'structures/phase.edi'
        source.write_text(source.read_text().replace('0.125()', '0.4()'))
        files = {p.relative_to(root): p.read_bytes() for p in root.rglob('*.edi')}
    else:
        relation = project.analysis.constraints['domain_relation']
        expression = relation.expression
        if entrance == 'edit':
            project.analysis.constraints.remove('domain_relation')
        parameters[0].value = 0.4

    def attempt():
        if entrance == 'edit':
            # Before: a new alias was refused for a problem the project already had.
            # After: an edit is refused only for what it adds (ADR-0024), here the relation.
            project.analysis.constraints.create(id='domain_relation', expression=expression)
        elif entrance == 'calculate':
            project.analysis.calculate()
        else:
            edi.Project.load(root)

    with pytest.raises(edi.DomainValidationError) as caught:
        attempt()
    if entrance == 'edit':
        assert 'domain_relation' not in project.analysis.constraints.names, (
            'ADR-0078 a refused relation edit must roll back the newly created constraint'
        )
    diagnostics = caught.value.diagnostics
    assert len(diagnostics) == 1, (
        'ADR-0078 a later physical relation failure must retain one structured diagnostic'
    )
    diagnostic = diagnostics[0]
    assert diagnostic.code.startswith('crysta.domain.constraint_'), (
        'ADR-0078 the consumer must retain the engine constraint domain code'
    )
    assert str(diagnostic.severity).lower().endswith('error'), (
        'ADR-0078 physical relation refusal must be an error rather than an editing warning'
    )
    assert 'domain_relation' in diagnostic.message, (
        'ADR-0078 the diagnostic must identify the later failing relation'
    )
    assert trial_domains.CASES[family][0] in diagnostic.message, (
        'ADR-0078 the diagnostic must identify the physical target'
    )
    assert tuple(p.value for p in parameters[1:]) == before[1:], (
        'ADR-0078 a later physical failure must leave every earlier dependent unapplied'
    )
    assert files == {p.relative_to(root): p.read_bytes() for p in root.rglob('*.edi')}, (
        'ADR-0078 a refused physical relation must not rewrite its input files'
    )
    parameters[0].value = 0.1
    if entrance == 'edit':
        project.analysis.constraints.create(id='domain_relation', expression=expression)
    project.analysis.calculate()
    assert parameters[1].value == pytest.approx(0.06, abs=1e-15), (
        'ADR-0078 a valid retry must complete the first authored affine relation'
    )
    expected = 1.5 if family == 'second-line' else 50 if family == 'monochromator' else 0.4
    assert parameters[2].value == pytest.approx(expected, abs=1e-13), (
        'ADR-0078 a valid retry must retain the closed-form physical value without clamping'
    )


@pytest.mark.parametrize('family', FAMILIES)
def test_an_edit_beside_a_failing_relation_goes_in_and_every_use_refuses(tmp_path, family):
    """An edit is refused only for the problem it adds; every use names the one that stands.

    Before: a new alias was refused for the relation that fails already. After: it is taken, and
    calculating and saving refuse (ADR-0024).
    """
    root = trial_domains.write(tmp_path / 'input', family, source_kind='chain')
    project = edi.Project.load(root)
    source, _, target = _parameters(project, family)
    files = {p.relative_to(root): p.read_bytes() for p in root.rglob('*.edi')}
    source.value = 0.4
    was = target.value
    cell = project.structures['phase'].cell
    project.analysis.aliases.create(id='edge', param=cell.length_c)
    assert 'edge' in project.analysis.aliases.names, (
        f'ADR-0024 an alias that adds no problem is taken beside the failing relation of {family}'
    )
    for use in (project.calculate, project.save):
        with pytest.raises(edi.DomainValidationError, match='domain_relation') as caught:
            use()
        assert trial_domains.CASES[family][0] in str(caught.value), (
            f'ADR-0078 {use.__name__} names the value that the failing relation drives'
        )
    assert files == {p.relative_to(root): p.read_bytes() for p in root.rglob('*.edi')}, (
        'ADR-0078 a refused save leaves the files as they were'
    )
    # A second relation with a problem of its own: an angle or a polarization outside its range.
    field, outside = (
        ('setup_polarization_coefficient', 1.6)
        if family == 'monochromator'
        else ('setup_monochromator_twotheta', 200)
    )
    second = getattr(project.experiments['bank'].instrument, field)
    project.analysis.aliases.create(id='second', param=second)
    with pytest.raises(edi.DomainValidationError, match='second_relation') as caught:
        project.analysis.constraints.create(
            id='second_relation', expression=f'second = 0 * source + {outside}'
        )
    assert f'bank.instrument.{field}' in str(caught.value), (
        'ADR-0024 the refusal names the value that the second relation drives'
    )
    assert 'domain_relation' not in str(caught.value), (
        'ADR-0024 the refusal is for the problem the edit adds, not for the one before it'
    )
    assert 'second_relation' not in project.analysis.constraints.names, (
        'ADR-0024 a second relation that cannot hold is refused and rolled back'
    )
    assert target.value == was, 'ADR-0078 no refusal writes the value that the relation drives'
    source.value = 0.1
    project.calculate()
