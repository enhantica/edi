# SPDX-License-Identifier: BSD-3-Clause
"""Built documentation images follow both schemes and bounded border contrast."""

import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import tempfile
from collections import defaultdict
from pathlib import Path
from urllib.parse import unquote, urlparse

import pytest

from tests.fixtures.report_evolution.observe_browser import chromium

ROOT = Path(__file__).resolve().parents[3]

# ADR-0060: the five drawings of the user guide's Concepts page, which have frames of their own.
# A name says where the light picture is; its dark twin has the same name in `dark/`.
UNFRAMED = frozenset(
    f'assets/concepts/{name}'
    for name in (
        'data-acquisition_instrument-v2.svg',
        'data-acquisition_raw-detector.webp',
        'data-reduction_pattern.webp',
        'data-analysis_fit.webp',
        'data-analysis_structure.webp',
    )
)
# ADR-0060: the pictures of a live conversation with the assistant, taken by hand.
TAKEN_BY_HAND = frozenset(
    f'assets/gui/assistant/assistant-{name}.webp'
    for name in (
        'approve',
        'ask',
        'connect',
        'fitted',
        'panel',
        'question',
        'ready',
        'result',
    )
)


def reference(name):
    spec = importlib.util.spec_from_file_location(
        'docs_image_' + name, ROOT / 'tests/fixtures/docs_image_reference' / (name + '.py')
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def luminance(channels):
    linear = [
        channel / 12.92 if channel <= 0.04045 else ((channel + 0.055) / 1.055) ** 2.4
        for channel in channels
    ]
    return sum(
        weight * channel for weight, channel in zip((0.2126, 0.7152, 0.0722), linear, strict=True)
    )


@pytest.fixture(scope='module')
def images(tmp_path_factory):
    site = Path(os.environ.get('EDI_DOCS_SITE', str(ROOT / 'website/_build'))).resolve()
    return observe_site(site, tmp_path_factory.mktemp('docs-image-reference'))


def observe_site(site, temporary):
    assert (site / 'index.html').is_file(), (
        'The image gate requires the actual built documentation site'
    )
    output = temporary / 'observed.json'
    browser_environment = ROOT / 'tools/installer/.pixi/envs/default'
    declared_python = browser_environment / ('python.exe' if os.name == 'nt' else 'bin/python')
    override = os.environ.get('EDI_DOCS_BROWSER_PYTHON')
    if override:
        command = [override]
    elif declared_python.is_file():
        command = [str(declared_python)]
    else:
        command = [
            'pixi',
            'run',
            '--frozen',
            '--manifest-path',
            str(ROOT / 'tools/installer/pixi.toml'),
            'python',
        ]
    log = temporary / 'browser.log'
    # Chrome keeps a socket in its profile and does not start when the path to it is long.
    with (
        log.open('w', encoding='utf-8') as stream,
        tempfile.TemporaryDirectory(prefix='edi-docs-') as profiles,
    ):
        result = subprocess.run(
            [
                *command,
                str(ROOT / 'tests/fixtures/docs_image_reference/observe.py'),
                str(site),
                str(output),
            ],
            stdout=stream,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=600,
            check=False,
            env={
                **os.environ,
                'BROWSER_EXECUTABLE': chromium(),
                'TMPDIR': profiles,
                'PYTHONDONTWRITEBYTECODE': '1',
            },
        )
        assert result.returncode == 0 and output.is_file(), (
            'The offline browser must observe the built site through its real scheme control: '
            + log.read_text(encoding='utf-8')[-8000:]
        )
    data = json.loads(output.read_text())
    assert data['pages'] and data['images'], 'The built-site image inventory must be nonempty'
    return site, data['prefix'], data['images']


def asset(site, source, prefix):
    parsed = urlparse(source)
    assert parsed.hostname == 'docs.invalid', (
        'Every content image must resolve within the built site'
    )
    assert parsed.path.startswith(prefix), 'An image must resolve within the deployed site prefix'
    path = (site / unquote(parsed.path[len(prefix) :])).resolve()
    assert path.is_relative_to(site) and path.is_file(), (
        'Every scheme-selected image must resolve to an existing built asset'
    )
    return path


def picture(path, site):
    """A built picture's place in the site, the same for both of its variants."""
    parts = path.relative_to(site).parts
    return '/'.join(part for part in parts[:-1] if part != 'dark') + '/' + parts[-1]


def shown_pictures(images):
    """The places of the content pictures that a reader sees, for each scheme."""
    site, prefix, rows = images
    shown = {'light': set(), 'dark': set()}
    for row in figures(rows):
        if row['visible']:
            shown[row['theme']].add(picture(asset(site, row['source'], prefix), site))
    return shown


def portraits(rows):
    """The photo and the contributors' pictures on the About page (ADR-0092)."""
    return [
        row
        for row in rows
        if row['document'] == 'about/index.html' and '/assets/about/' in row['source']
    ]


def figures(rows):
    """Every content image but the portraits: what has a light and a dark variant and a border."""
    people = [id(row) for row in portraits(rows)]
    return [row for row in rows if id(row) not in people]


def test_about_page_shows_each_person_with_one_picture_in_both_schemes(images):
    site, prefix, rows = images
    listed = re.findall(
        r'^  github: (\S+)$',
        (ROOT / 'website/contributors.yml').read_text(encoding='utf-8'),
        re.MULTILINE,
    )
    people = {'andrew-sazonov.jpg', *(f'contributors/{login}.png' for login in listed)}
    expected = {site / 'assets/about' / name for name in people}
    shown = {'light': {}, 'dark': {}}
    for row in portraits(rows):
        assert row['visible'] and row['loaded'], 'ADR-0092: every portrait is shown and loads'
        shown[row['theme']][asset(site, row['source'], prefix)] = row
    assert set(shown['light']) == set(shown['dark']) == expected, (
        'ADR-0092: the About page shows the photo and each listed contributor, '
        'the same pictures in both schemes'
    )
    for path in expected:
        light, dark = shown['light'][path], shown['dark'][path]
        if path.parent.name == 'contributors':
            assert light['borderWidth'] > 0 and light['border'] != dark['border'], (
                'ADR-0092: a contributor has a thin border that takes the colours of the scheme'
            )
        else:
            assert light['borderWidth'] == dark['borderWidth'] == 0, (
                'ADR-0092: the photo is a plain circle without a border'
            )


def test_every_content_image_resolves_distinct_scheme_variants(images):
    site, prefix, rows = images
    rows = figures(rows)
    groups = defaultdict(lambda: defaultdict(set))
    for row in rows:
        identity = row['document'], row['key']
        groups[identity]  # Inventory required slots before filtering active variants.
        if not row['visible']:
            continue
        assert row['loaded'], 'Every visible content image, including the hero, must load'
        groups[identity][row['theme']].add(asset(site, row['source'], prefix))
    assert any(row['hero'] and row['document'] == 'index.html' for row in rows), (
        'The built image inventory must include the landing hero container'
    )
    for identity, themes in groups.items():
        assert set(themes) == {'light', 'dark'} and all(
            len(paths) == 1 for paths in themes.values()
        ), 'Each logical content image must select exactly one variant in each scheme: ' + str(
            identity
        )
        light, dark = next(iter(themes['light'])), next(iter(themes['dark']))
        assert (
            light != dark
            and hashlib.sha256(light.read_bytes()).digest()
            != hashlib.sha256(dark.read_bytes()).digest()
        ), 'Light and dark variants must resolve to distinct existing image bytes: ' + str(
            identity
        )


def check_borders(images, unframed):
    site, prefix, rows = images
    for theme, shown in shown_pictures(images).items():
        gone = sorted(unframed - shown)
        assert not gone, (
            'ADR-0060: each picture on the list of those without a border is still shown, '
            f'else its name leaves the list; not shown in the {theme} scheme: {gone}'
        )
    colours = defaultdict(lambda: defaultdict(set))
    for row in figures(rows):
        if not row['visible']:
            continue
        place = picture(asset(site, row['source'], prefix), site)
        if place in unframed:
            assert row['borderWidth'] == 0, (
                f'ADR-0060: {place} has a frame of its own and no border of the site'
            )
            continue
        assert row['borderWidth'] > 0 and row['borderAlpha'] > 0, (
            'Every content image must have a visible computed border in its active scheme: '
            f'{place} on {row["document"]}, {row["theme"]}'
        )
        colours[row['document'], row['key']][row['theme']].add(tuple(row['border']))
        border, page = luminance(row['border']), luminance(row['page'])
        contrast = (max(border, page) + 0.05) / (min(border, page) + 0.05)
        direction = border > page if row['theme'] == 'dark' else border < page
        assert direction and 1.01 <= contrast <= 1.25, (
            'A border must be darker in light mode and lighter in dark mode, with contrast '
            f'1.01 through 1.25: {row["document"]}, {row["theme"]}, observed {contrast}'
        )

    for identity, themes in colours.items():
        assert set(themes) == {'light', 'dark'} and themes['light'].isdisjoint(themes['dark']), (
            'Computed image border colours must change with the active scheme: ' + str(identity)
        )


def test_every_image_border_has_a_small_step_in_the_required_direction(images):
    check_borders(images, UNFRAMED)


@pytest.mark.parametrize(
    ('unframed', 'refusal'),
    [
        (('diagram.png',), None),
        ((), r'visible computed border.*assets/gui/diagram\.png'),
        (('diagram.png', 'gone.png'), r'not shown.*assets/gui/gone\.png'),
        (('diagram.png', 'ordinary.png'), r'assets/gui/ordinary\.png has a frame of its own'),
    ],
    ids=['listed', 'not-listed', 'listed-but-gone', 'listed-with-a-border'],
)
def test_only_a_listed_picture_goes_without_a_border(tmp_path, unframed, refusal):
    site, _, _ = reference('build').build(tmp_path, 'unframed-svg')
    witness = observe_site(site, tmp_path)
    listed = frozenset(f'assets/gui/{name}' for name in unframed)
    if refusal:
        with pytest.raises(AssertionError, match=refusal):
            check_borders(witness, listed)
    else:
        check_borders(witness, listed)


def capture_plan(images, by_hand=TAKEN_BY_HAND):
    site, prefix, rows = images
    rows = figures(rows)
    path = Path(
        os.environ.get('EDI_DOCS_CAPTURE_MANIFEST', str(site / 'assets/capture-manifest.json'))
    )
    assert path.is_file(), 'The capture command must publish its image manifest'
    manifest = json.loads(path.read_text(encoding='utf-8'))
    assert (
        isinstance(manifest.get('command'), list)
        and manifest['command']
        and all(isinstance(part, str) and part for part in manifest['command'])
    ), 'The capture manifest must identify its one executable capture command'
    assert isinstance(manifest.get('images'), list), (
        'The capture manifest must list its theme image outputs'
    )
    declared = {(item['theme'], (site / item['path']).resolve()) for item in manifest['images']}
    required = {
        (row['theme'], asset(site, row['source'], prefix)) for row in rows if row['visible']
    }
    missing = {'light': set(), 'dark': set()}
    for theme, path in required - declared:
        missing[theme].add(picture(path, site))
    for theme, shown in shown_pictures(images).items():
        gone = sorted(by_hand - shown)
        assert not gone, (
            'ADR-0060: each picture on the list of those taken by hand is still shown, '
            f'else its name leaves the list; not shown in the {theme} scheme: {gone}'
        )
        assert missing[theme] == by_hand, (
            'The capture command manifest must include every built content image in both themes '
            f'but those taken by hand (ADR-0060). In the {theme} scheme, '
            f'neither taken by the command nor on the list: {sorted(missing[theme] - by_hand)}; '
            f'on the list, yet taken by the command: {sorted(by_hand - missing[theme])}'
        )
    return manifest, {
        (theme, path.relative_to(site).as_posix())
        for theme, path in required & declared
        if path.relative_to(site).as_posix().startswith('assets/gui/')
    }


def test_capture_command_manifest_covers_every_theme_image(images):
    capture_plan(images)


@pytest.mark.parametrize(
    ('left_out', 'by_hand', 'refusal'),
    [
        (('diagram.png',), ('diagram.png',), None),
        (('diagram.png',), (), r'nor on the list: .*assets/gui/diagram\.png.*; on'),
        ((), ('diagram.png',), r'yet taken by the command: .*assets/gui/diagram\.png'),
        (('diagram.png',), ('diagram.png', 'gone.png'), r'not shown.*assets/gui/gone\.png'),
    ],
    ids=['listed', 'not-listed', 'listed-but-captured', 'listed-but-gone'],
)
def test_only_a_listed_picture_is_taken_by_hand(tmp_path, left_out, by_hand, refusal):
    site, _, manifest = reference('build').build(tmp_path)
    manifest['images'] = [
        row for row in manifest['images'] if Path(row['path']).name not in left_out
    ]
    (site / 'assets/capture-manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
    witness = observe_site(site, tmp_path)
    listed = frozenset(f'assets/gui/{name}' for name in by_hand)
    if refusal:
        with pytest.raises(AssertionError, match=refusal):
            capture_plan(witness, listed)
    else:
        _, captured = capture_plan(witness, listed)
        assert captured == {(row['theme'], row['path']) for row in manifest['images']}, (
            'The capture command still has to make every picture that is not taken by hand'
        )


COMMITTED_MANIFEST = json.loads(
    (ROOT / 'website/surfaces/docs/assets/capture-manifest.json').read_text(encoding='utf-8')
)
CAPTURE_PARTS = reference('capture').app_parts(COMMITTED_MANIFEST)


def test_the_capture_parts_hold_every_app_picture_of_the_site(images):
    manifest, required = capture_plan(images)
    assert reference('capture').app_parts(manifest) == CAPTURE_PARTS, (
        'The capture parts below are those of the built site'
    )
    lost = sorted(required - set().union(*CAPTURE_PARTS.values()))
    assert not lost, f'Every app picture that the site shows is taken by one of the parts: {lost}'


@pytest.fixture(scope='module')
def checkout_examples():
    spec = importlib.util.spec_from_file_location(
        'docs_replay_plans', ROOT / 'tools/docs/replay_plans.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.checkout_sources()


@pytest.mark.parametrize('part', sorted(CAPTURE_PARTS), ids='-'.join)
def test_the_capture_command_freshly_produces_each_set_in_each_theme(
    part, checkout_examples, tmp_path, monkeypatch
):
    """All parts together take every app picture; each ends within the time a test has in CI."""
    monkeypatch.setenv('EDI_ONLINE_SOURCES', checkout_examples)
    expected = CAPTURE_PARTS[part]
    assert (
        reference('capture').execute(ROOT, COMMITTED_MANIFEST, expected, tmp_path, part=part)
        == expected
    ), f'The capture command takes every picture of {part[0]} in the {part[1]} theme anew'
    assert not (tmp_path / 'source/.pixi').exists(), (
        "The capture runs in the project's environment and installs none in its copy"
    )
    shutil.rmtree(tmp_path / 'source')


# ADR-0060: pictures the capture command lists without taking them, and why none is the app.
NOT_APP_PICTURES = {
    'assets/interfaces/command-line.png': 'a terminal',
    'assets/interfaces/python-notebook.png': 'a notebook',
    'assets/learning/initial.svg': 'a chart before a fit, drawn by a script',
    'assets/learning/refined.svg': 'a chart after a fit, drawn by a script',
    'assets/learning/gui/initial.svg': 'the first chart in the style of the app',
    'assets/learning/gui/refined.svg': 'the second chart in the style of the app',
    **dict.fromkeys(UNFRAMED, 'a drawing of the Concepts page'),
}


def test_the_manifest_lists_no_other_picture_that_it_does_not_take():
    listed = {
        item['path'].replace('/dark/', '/')
        for item in COMMITTED_MANIFEST['images']
        if not item['path'].startswith('assets/gui/')
    }
    assert listed == set(NOT_APP_PICTURES), (
        'A picture of the app belongs in assets/gui, where the capture command takes it again. '
        'Any other picture is named here with what it shows: '
        f'{sorted(listed ^ set(NOT_APP_PICTURES))}'
    )


@pytest.mark.parametrize(
    'fault',
    [
        None,
        'capture-missing-command',
        'capture-fails',
        'capture-omits-output',
        'capture-broken-output',
        'capture-incomplete-pixels',
    ],
)
def test_stale_site_images_cannot_replace_capture_execution(tmp_path, fault):
    _, project, manifest = reference('build').build(tmp_path, fault)
    required = {(row['theme'], row['path']) for row in manifest['images']}
    if fault == 'capture-incomplete-pixels':
        assert all(
            reference('capture').valid_png(project / 'inputs' / row['path'])
            for row in manifest['images']
        ), 'The incomplete-pixel control must pass the old container-only predicate'
    run = tmp_path / 'run'
    run.mkdir()
    if fault:
        with pytest.raises(AssertionError, match='capture'):
            reference('capture').execute(project, manifest, required, run)
    else:
        assert reference('capture').execute(project, manifest, required, run) == required, (
            'The independent executable producer must freshly satisfy the capture inventory'
        )


@pytest.mark.parametrize('fault', [None, 'hidden-slot', 'undecodable-svg'])
def test_required_image_slots_and_decoding_reach_the_browser_witness(tmp_path, fault):
    site, _, _ = reference('build').build(tmp_path, fault)
    observed = tmp_path / 'observed'
    observed.mkdir()
    witness = observe_site(site, observed)
    if fault:
        with pytest.raises(AssertionError, match=r'logical content image|must load'):
            test_every_content_image_resolves_distinct_scheme_variants(witness)
    else:
        test_every_content_image_resolves_distinct_scheme_variants(witness)
        check_borders(witness, frozenset())
        assert all('hero' not in row['source'] for row in witness[2]), (
            'The valid landing hero control must use ordinary asset names'
        )
        shown = [Path(row['source']).name for row in witness[2] if row['visible']]
        assert sorted(shown) == ['diagram.png', 'diagram.png', 'ordinary.png', 'ordinary.png'], (
            'A picture drawn inside a content SVG counts in both schemes, like an ordinary one; '
            "the seasonal picture of the site's logo in the menu does not"
        )
