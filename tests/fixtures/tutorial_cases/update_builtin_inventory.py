"""Record the expected app roster from the authored learning-path section order."""

import json
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


TOURS = {
    'interface': 'Getting around',
    'tour-sidebar': 'Sidebar in depth',
    'tour-preferences': 'Preferences and the assistant',
}


def learning_path(root=ROOT):
    sections = yaml.safe_load(
        (root / 'docs/user/lessons/sections.yml').read_text(encoding='utf-8')
    )['sections']
    return [f'lesson-{lesson}' for section in sections for lesson in section['lessons']]


def build():
    lessons = learning_path()
    required = [*TOURS, *lessons]
    app = json.loads((HERE / 'app-tutorials.json').read_text())
    app['source'] = 'The three approved tours and the authored lesson section order.'
    app['required'] = required
    app.pop('legacy', None)
    app['auxiliary'] = TOURS
    app['placementCases'] = {}
    for lesson in lessons:
        record_path = (
            ROOT / 'docs/user/lessons/records' / (lesson.removeprefix('lesson-') + '.yml')
        )
        record = yaml.safe_load(record_path.read_text(encoding='utf-8'))
        cases = record.get('start', {}).get('cases', [])
        if cases:
            app['placementCases'][lesson] = cases[0]['case']
    presentation = json.loads((HERE / 'presentation.json').read_text())
    presentation['builtins'] = TOURS
    onboarding_path = ROOT / 'tests/fixtures/onboarding/contracts.json'
    onboarding = json.loads(onboarding_path.read_text())
    onboarding['tutorial_manifest']['ids'] = required
    onboarding['tutorial_manifest']['step_fields'] = ['text', 'target']
    for path, value in [
        (HERE / 'app-tutorials.json', app),
        (HERE / 'presentation.json', presentation),
        (onboarding_path, onboarding),
    ]:
        path.write_text(json.dumps(value, indent=2) + '\n')


if __name__ == '__main__':
    build()
