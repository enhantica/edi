# SPDX-License-Identifier: BSD-3-Clause
"""Built documentation images follow both schemes and bounded border contrast."""

import hashlib
import importlib.util
import json
import os
import re
import subprocess
import tempfile
from collections import defaultdict
from pathlib import Path
from urllib.parse import unquote, urlparse

import pytest

from tests.fixtures.report_evolution.observe_browser import chromium

ROOT = Path(__file__).resolve().parents[3]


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


def test_every_image_border_has_a_small_step_in_the_required_direction(images):
    rows = figures(images[2])
    colours = defaultdict(lambda: defaultdict(set))
    for row in rows:
        if not row['visible']:
            continue
        assert row['borderWidth'] > 0 and row['borderAlpha'] > 0, (
            'Every content image must have a visible computed border in its active scheme'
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


def capture_plan(images):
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
    assert required <= declared, (
        'The capture command manifest must include every built content image in both themes'
    )
    return manifest, {
        (theme, path.relative_to(site).as_posix())
        for theme, path in required
        if path.relative_to(site).as_posix().startswith('assets/gui/')
    }


def test_capture_command_manifest_covers_every_theme_image(images):
    capture_plan(images)


def test_declared_capture_command_freshly_produces_the_required_app_images(images, tmp_path):
    manifest, required = capture_plan(images)
    reference('capture').execute(ROOT, manifest, required, tmp_path)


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
        test_every_image_border_has_a_small_step_in_the_required_direction(witness)
        assert all('hero' not in row['source'] for row in witness[2]), (
            'The valid landing hero control must use ordinary asset names'
        )
        shown = [Path(row['source']).name for row in witness[2] if row['visible']]
        assert sorted(shown) == ['diagram.png', 'diagram.png', 'ordinary.png', 'ordinary.png'], (
            'A picture drawn inside a content SVG counts in both schemes, like an ordinary one; '
            "the seasonal picture of the site's logo in the menu does not"
        )
