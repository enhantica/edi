"""Release presentation from literal publication examples and GitHub label metadata."""

import importlib.util
import json
import re
from pathlib import Path

import markdown
import pytest
from defusedxml import ElementTree

ROOT = Path(__file__).resolve().parents[3]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PLAN = load('presentation_plan', 'tools/release/plan.py')
DOCS = load('presentation_docs', 'website/render_release_notes.py')
URL = 'https://github.com/enhantica/edi/releases/tag/v2026.11.14'
# Public GitHub label descriptions, read from the repository labels API.
# https://api.github.com/repos/enhantica/edi/labels?per_page=100
LABELS = [
    ('desktop', 'fa5-desktop', 'desktop', 'Affects the EasyDiffraction desktop app'),
    ('web', 'fa5-globe', 'web', 'Affects the EasyDiffraction web app'),
    ('python', 'simple-python', 'py', 'Affects the Python API in scripts or notebooks'),
    ('cli-python', 'simple-python', 'cli-py', 'Affects the CLI installed from the Python package'),
    ('cli-standalone', 'fa5-terminal', 'cli', 'Affects the standalone CLI executable'),
]


@pytest.mark.parametrize('preview', [False, True])
@pytest.mark.parametrize(
    ('version', 'date', 'expected'),
    [
        ('2026.11.14', '2026-11-13', 'v2026.11.14 · 13 Nov 2026'),
        ('2026.12.4', '2027-01-03', 'v2026.12.4 · 3 Jan 2027'),
        ('2028.02.9', '2028-02-29', 'v2028.02.9 · 29 Feb 2028'),
        ('2027.12.0', '2027-12-31', 'v2027.12.0 · 31 Dec 2027'),
    ],
)
def test_release_title_shows_the_tag_and_full_date(version, date, expected, preview):
    title = expected + (' preview' if preview else '')
    assert PLAN.release_title(version, date, preview=preview) == title, (
        'Titles use the v-tag, middle dot, full date with an unpadded day, and preview marker'
    )


def release(*, body):
    return {
        'draft': False,
        'prerelease': False,
        'tag_name': 'v2026.11.14',
        'name': 'An old Stable title',
        'published_at': '2027-01-03T23:45:00Z',
        'html_url': URL,
        'body': body,
    }


def test_generated_notes_start_at_the_first_change_section_without_an_inner_title():
    notes = PLAN.markdown_notes({
        'version': '2026.11.14',
        'notes': {
            'Added': [],
            'Fixed': [{'title': 'Keep zoom during reload'}],
            'Changed': [{'title': 'Show parameter names clearly'}],
        },
    })
    assert notes == (
        '## 🔄 Changed\n\n- Show parameter names clearly\n\n'
        '## 🐞 Fixed\n\n- Keep zoom during reload\n'
    ), 'Notes preserve nonempty change sections and items without an inner release title'


@pytest.mark.parametrize('recorded', [False, True])
@pytest.mark.parametrize('emoji', [False, True])
def test_whats_new_links_the_release_title_directly_to_its_change_sections(recorded, emoji):
    body = (
        '# EasyDiffraction 2026.11.14\n\n'
        '## \u2795 Added\n\n- Add a plot action\n\n'
        '## 🔄 Changed\n\n- Label the plot actions\n\n'
        '## 🐞 Fixed\n\n- Keep zoom\n'
    )
    if not emoji:
        body = body.replace('\u2795 ', '').replace('🔄 ', '').replace('🐞 ', '')
    if recorded:
        body += '\n<!-- edi release date 2026-11-13 -->\n'
    current = release(body=body)
    page = DOCS.render([[current, {**current, 'draft': True, 'name': 'Private draft'}]])
    title = 'v2026.11.14 · 13 Nov 2026' if recorded else 'v2026.11.14 · 3 Jan 2027'
    heading = f'## [{title}]({URL})'
    assert [line for line in page.splitlines() if line.startswith('## ')] == [heading], (
        'The linked release heading shows the full recorded date or the publication date'
    )
    expected = (
        '**<span class="ed-icon" aria-hidden="true">&#61525;</span> Added**\n\n'
        '- Add a plot action\n\n'
        '**<span class="ed-icon" aria-hidden="true">&#61473;</span> Changed**\n\n'
        '- Label the plot actions\n\n'
        '**<span class="ed-icon" aria-hidden="true">&#61832;</span> Fixed**\n\n'
        '- Keep zoom\n'
    )
    sections = re.split(r'\n{2,}', page.partition(heading + '\n')[2].strip())
    assert sections[:6] == expected.strip().split('\n\n'), (
        'Change sections directly follow release headings, without extra channel/date/link lines'
    )
    assert (
        '# EasyDiffraction' not in page and 'Stable' not in page and 'Private draft' not in page
    ), 'Inner version headings, channel titles and unpublished drafts stay out of published notes'


def test_whats_new_preserves_handwritten_sections_from_published_notes():
    body = '## 🐞 Fixed\n\n- Keep zoom\n\n## Known issues\n- A known issue\n'
    page = DOCS.render([[release(body=body)]])
    assert '**Known issues**\n\n- A known issue' in page, (
        'Handwritten section names and their lists survive when published notes are displayed'
    )


def test_release_authoring_still_refuses_unrecognized_sections():
    body = '## 🐞 Fixed\n\n- Keep zoom\n\n## Known issues\n\n- A known issue\n'
    with pytest.raises(ValueError, match='Known issues'):
        PLAN.release_body(body, '2026-11-13')


def test_interface_pills_and_legend_use_short_labels_and_the_public_label_descriptions():
    body = PLAN.markdown_notes({
        'version': '2026.11.14',
        'notes': {
            'Fixed': [{'title': 'Keep controls consistent', 'interfaces': [r[0] for r in LABELS]}]
        },
    })
    page = DOCS.render([[release(body=body)]])
    legend, _, notes = page.partition('\n## [')
    # Emphasis is styling; the icon, short label and description carry the contract.
    legend, notes, plain = (text.replace('**', '') for text in (legend, notes, page))
    for _, icon, short, description in LABELS:
        pill = f':{icon}: {short}{{ .ed-release-interface }}'
        assert '- ' + pill + ' ' + description in legend, (
            'Short interface pills use independently recorded GitHub label descriptions'
        )
        assert notes.count(pill) == 1 and plain.count(pill) == 2, (
            'Every affected interface appears once beside the change and once in the legend'
        )
    assert '[interface]' not in page and '`desktop`' not in notes, (
        'User-facing interface pills replace process prefixes and raw source-label markup'
    )


def github_releases():
    fixture = ROOT / 'tests/fixtures/releases/whats-new-github-releases.json'
    return {
        entry['tag_name']: entry
        for entry in json.loads(fixture.read_text(encoding='utf-8'))['releases']
    }


def changelog_html(pages):
    html = markdown.markdown(DOCS.render(pages), extensions=['attr_list'])
    return ElementTree.fromstring(f'<article>{html}</article>')


@pytest.mark.parametrize('draft_only', [False, True], ids=['recorded', 'draft-only'])
def test_whats_new_excludes_prereleases_and_drafts(draft_only):
    releases = github_releases()
    if draft_only:
        releases['v26.19.1']['prerelease'] = False
    page = changelog_html([
        [releases[tag] for tag in ('v26.18.1', 'v26.19.1', 'v26.18.2', 'v2026.11.31')]
    ])
    links = page.findall('./h2/a')
    assert [link.get('href') for link in links] == [releases['v2026.11.31']['html_url']], (
        'Both v26.18 prereleases and the unpublished draft stay off the changelog'
    )
    assert links[0].text == releases['v2026.11.31']['name'], (
        'The old calendar release keeps its published name'
    )


def test_whats_new_orders_published_releases_by_version():
    releases = github_releases()
    newer = releases['v26.20']
    older = releases['v26.19']
    original = releases['v2026.11.31']
    # The recorded stable releases agree in both orders. Swap the two dates to distinguish them.
    newer['published_at'], older['published_at'] = older['published_at'], newer['published_at']
    page = changelog_html([[older, original], [newer]])
    assert [link.get('href') for link in page.findall('./h2/a')] == [
        newer['html_url'],
        older['html_url'],
        original['html_url'],
    ], 'Release order follows the version even when the lower tag was published later'


def test_whats_new_renders_separate_list_items_with_their_own_chips():
    release_record = github_releases()['v26.18']
    page = changelog_html([[release_record]])
    release_heading = page.find('./h2[a]')
    release_notes = list(page)[list(page).index(release_heading) + 1 :]
    items = [item for section in release_notes if section.tag == 'ul' for item in section]
    changes = [
        ('Install any combination', ['desktop']),
        ('Switch between assistant accounts', ['desktop']),
        ('Enable on-device voice input', ['desktop']),
        ('Use type IV magnetic space groups', ['desktop', 'web', 'py', 'cli-py', 'cli']),
    ]
    assert len(items) == len(changes), 'Each change in the release excerpt has its own list item'
    for item, (start, labels) in zip(items, changes, strict=True):
        assert (item.text or '').startswith(start), 'Each list item shows its original change'
        chips = item.findall(".//strong[@class='ed-release-interface']")
        assert [chip.text.split()[-1] for chip in chips] == labels, (
            'Each change carries exactly the interface chips in its GitHub release notes'
        )
