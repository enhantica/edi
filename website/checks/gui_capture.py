# SPDX-License-Identifier: BSD-3-Clause
"""Validate a source-matched native GUI walkthrough before publishing its assets."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import struct
from pathlib import Path

SIZE = [1480, 800]
PAGES = ['project', 'structure', 'experiment', 'analysis', 'report']
HOME_PATH = re.compile(
    r'(?<![\w./\\-])(?:file:/+)?(?:[/\\]+(?:home|users|root)(?:[/\\]|$)|~[/\\])',
    re.IGNORECASE,
)


def require(condition: object, message: str) -> None:
    if not condition:
        raise ValueError(message)


def local_file(root: Path, value: object) -> Path:
    require(isinstance(value, str) and bool(value), 'Missing artifact filename')
    path = (root / value).resolve()
    require(path.is_relative_to(root.resolve()) and path.is_file(), f'Invalid artifact: {value}')
    return path


def read_json(path: Path) -> dict:
    value = json.loads(path.read_text(encoding='utf-8'))
    require(isinstance(value, dict), f'Expected an object in {path.name}')
    require(not has_home_path(value), f'{path.name} contains a personal path')
    return value


def has_home_path(value: object) -> bool:
    if isinstance(value, str):
        return HOME_PATH.search(value) is not None
    if isinstance(value, list):
        return any(has_home_path(item) for item in value)
    if isinstance(value, dict):
        return any(has_home_path(key) or has_home_path(item) for key, item in value.items())
    return False


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def image_size(path: Path) -> list[int]:
    """A PNG's or WebP's width and height, read from its header."""
    data = path.read_bytes()[:32]
    if data[:8] == b'\x89PNG\r\n\x1a\n' and len(data) >= 24:
        return list(struct.unpack('>II', data[16:24]))
    require(data[:4] == b'RIFF' and data[8:12] == b'WEBP' and len(data) >= 30, 'Invalid image')
    chunk = data[12:16]
    if chunk == b'VP8X':
        return [
            1 + int.from_bytes(data[24:27], 'little'),
            1 + int.from_bytes(data[27:30], 'little'),
        ]
    if chunk == b'VP8L':
        bits = int.from_bytes(data[21:25], 'little')
        return [1 + (bits & 0x3FFF), 1 + ((bits >> 14) & 0x3FFF)]
    require(chunk == b'VP8 ', 'Invalid WebP')
    return [
        int.from_bytes(data[26:28], 'little') & 0x3FFF,
        int.from_bytes(data[28:30], 'little') & 0x3FFF,
    ]


def _check_identity(root: Path, manifest: dict, workflow: str, *, groups: bool = False) -> str:
    """Check the bundle's workflow, fixture and sources; return the reference kind."""
    require(workflow in {'creation', 'reference', 'tutorial'}, 'Unknown capture workflow')
    require(manifest.get('workflow', 'creation') == workflow, 'Wrong capture workflow')
    require(
        manifest.get('schema') == 1 and manifest.get('status') == 'complete',
        'Capture is incomplete',
    )
    require(
        bool(re.fullmatch(r'[a-z0-9][a-z0-9_-]*', manifest.get('example', ''))),
        'Invalid walkthrough example id',
    )
    fixture = manifest.get('fixture')
    if fixture is not None:
        require(fixture.get('id') == manifest['example'], 'Fixture and example id disagree')
    reference_kind = 'tutorial' if workflow == 'tutorial' else 'scan'
    # A simulation's tutorial calculates without measured data: nothing to fit.
    if workflow == 'tutorial' and (fixture or {}).get('values', {}).get('purpose') == [
        'simulation'
    ]:
        reference_kind = 'simulation'
    if groups:
        require(workflow == 'reference', 'A group capture is a reference capture')
        reference_kind = 'groups'
    elif workflow == 'reference':
        modes = (fixture or {}).get('values', {}).get('fittingMode', [])
        require(
            any(mode in {'sequential', 'independent', 'joint'} for mode in modes),
            'Reference requires a scan or joint-fit fixture',
        )
        reference_kind = 'joint' if 'joint' in modes else 'scan'
    # A tutorial loads its blocks from the collection; its bundle keeps no copied inputs.
    for dependency in [] if workflow == 'tutorial' else manifest.get('dependencies', []):
        require(
            sha256(local_file(root, dependency.get('file'))) == dependency.get('sha256'),
            'A data dependency changed',
        )
    require(manifest.get('logical_size') == SIZE, 'Wrong capture size')
    revision = manifest.get('source_revision', '')
    require(bool(re.fullmatch(r'[0-9a-f]{40}', revision)), 'Capture needs a clean source revision')
    require(
        bool(re.fullmatch(r'[0-9a-f]{64}', manifest.get('binary_sha256', ''))),
        'Missing app identity',
    )
    script = local_file(root, 'walkthrough.js')
    require(sha256(script) == manifest.get('script_sha256'), 'Walkthrough script changed')
    require(
        not has_home_path(script.read_text(encoding='utf-8')),
        'Walkthrough script contains a personal path',
    )
    return reference_kind


def _check_inputs(root: Path, manifest: dict) -> bool:
    """Check the declared tutorial inputs; return whether measured data is a separate input."""
    inputs = manifest.get('inputs', {})
    raw_inputs = 'data' in inputs
    require(
        set(inputs)
        == ({'structure', 'experiment', 'data'} if raw_inputs else {'structure', 'experiment'}),
        'Separate, declared tutorial inputs are required',
    )
    if raw_inputs:
        require(
            Path(inputs['structure']['file']).suffix == '.cif'
            and Path(inputs['data']['file']).suffix == '.xye',
            'The realistic walkthrough requires CIF and measured XYE inputs',
        )
    for item in inputs.values():
        require(
            sha256(local_file(root, item.get('file'))) == item.get('sha256'),
            'An input file changed',
        )
    return raw_inputs


def _wavelength_actions(actions: list[str]) -> list[str]:
    """How the walkthrough sets the wavelength: opened, typed and committed in the app's editor.

    The parameter's popup is the editor; a bundle captured before it typed into the cell itself.
    """
    popup = 'fill:instrument.setup_wavelength.menu.popup.value='
    if any(action.startswith(popup) for action in actions):
        return ['instrument.setup_wavelength', popup, 'key:Return']
    return ['fill:instrument.setup_wavelength=', 'key:Return']


def _check_actions(
    manifest: dict,
    workflow: str,
    *,
    raw_inputs: bool,
    groups: bool = False,
    simulation: bool = False,
) -> None:
    actions = [item.get('action', '') for item in manifest.get('actions', [])]
    loads = [
        a
        for a in actions
        if a.startswith(('examples.open.', 'open-project:', 'open-cli-project:'))
    ]
    if workflow == 'creation':
        require(not loads, 'Walkthrough opened a whole project')
    elif workflow == 'tutorial':
        # A scan tutorial opens its own example, whose project holds the scan's datasets.
        require(
            loads in ([], ['examples.open.' + manifest['example']]),
            'A tutorial may open only its own example',
        )
    else:
        require(
            loads == ['open-cli-project:' + manifest['example']],
            'Reference must open only its declared example',
        )
    expected = [
        'home.start',
        'project.create',
        'createProject.accept',
        'import-structure:',
        'import-experiment:',
        'statusBar.fit.button',
        'wait-fit',
        'close-fit-results',
    ]
    if raw_inputs and workflow == 'creation':
        expected = [
            'home.start',
            'project.create',
            'createProject.accept',
            'import-structure:',
            'experiments.create',
            'import-data:',
            *_wavelength_actions(actions),
            'excludedRegions.append',
            'background.estimate',
            'parameters.freeHeader.fixed',
            'parameters.freeHeader.free',
            'statusBar.fit.button',
            'wait-fit',
            'close-fit-results',
        ]
    if workflow == 'reference':
        expected = [loads[0], 'statusBar.fit.button', 'wait-fit', 'close-fit-results']
    if workflow == 'tutorial':
        # An Application tutorial loads its blocks with Load > From web... and fits in stages.
        opened = loads or ['project.create', 'createProject.accept', 'onlineLoad.row.0']
        fitted = [] if simulation else ['statusBar.fit.button', 'wait-fit', 'close-fit-results']
        expected = ['home.start', *opened, *fitted]
        if any(action.startswith('assistant-attach:') for action in actions):
            # The AI assistant tutorial: the assistant gets the files and does the work itself.
            expected = [
                'assistant.toggle',
                'assistant-attach:',
                'assistant.send',
                'wait-assistant',
            ]
    if groups:
        expected = [loads[0]]
    position = -1
    for action in expected:
        candidates = [
            i
            for i, value in enumerate(actions)
            if i > position
            and (value.startswith(action) if action.endswith((':', '=')) else value == action)
        ]
        require(bool(candidates), f'Missing or out-of-order action: {action}')
        position = candidates[0]


def _check_scene_state(scene: dict, metadata: dict, workflow: str, reference_kind: str) -> None:
    """Check that the native state behind a scene matches what the scene claims to show."""
    state = metadata.get('state', {})
    require(
        state.get('page') == scene.get('page') and state.get('sidebar') == scene.get('sidebar'),
        'Scene and native state disagree',
    )
    if scene.get('sidebar'):
        selected = [t.get('label') for t in state.get('sidebar_tabs', []) if t.get('checked')]
        require(
            selected == [scene['sidebar']], 'Sidebar label does not match its native selection'
        )
    fit_phase = metadata.get('fit_phase', '')
    require(
        fit_phase in {'', 'setup'} and (fit_phase != 'setup' or scene.get('page') == 'analysis'),
        'Only explicit Analysis setup scenes may precede fitting',
    )
    if scene.get('page') in {'analysis', 'report'}:
        require(
            not state.get('fit_running')
            and not state.get('fit_results_open')
            and (
                fit_phase == 'setup'
                or reference_kind == 'simulation'
                or state.get('fit_result_rows', 0) > 0
            ),
            'Analysis setup must be idle; result scenes need a completed fit and closed popup',
        )
        if workflow == 'reference' and reference_kind == 'scan':
            require(
                state.get('scan_total', 0) > 1
                and state.get('scan_fitted') == state['scan_total']
                and state.get('scan_failed') == 0,
                'Scan reference needs a completed fit for every dataset',
            )
        if workflow == 'reference' and reference_kind == 'joint':
            require(state.get('experiments', 0) > 1, 'Joint reference needs several experiments')


def _check_highlights(metadata: dict) -> None:
    items = metadata.get('items', {})
    for target in metadata.get('highlights', []):
        item = items.get(target, {})
        bounds = item.get('visible_bounds', [])
        require(
            not item.get('ambiguous')
            and len(bounds) == 4
            and all(isinstance(v, (int, float)) and math.isfinite(v) for v in bounds),
            f'Invalid annotation target: {target}',
        )
        x, y, width, height = bounds
        require(
            x >= -0.1
            and y >= -0.1
            and width > 0
            and height > 0
            and x + width <= SIZE[0] + 0.1
            and y + height <= SIZE[1] + 0.1,
            f'Annotation lies outside the image: {target}',
        )


def _scene_metadata(
    root: Path, manifest: dict, scene: dict, workflow: str, reference_kind: str
) -> dict:
    """Check a captured scene's image and metadata; return the metadata."""
    name = scene.get('id')
    revision = manifest.get('source_revision', '')
    image = local_file(root, scene.get('image'))
    metadata = read_json(local_file(root, scene.get('metadata')))
    require(
        metadata.get('id') == name and metadata.get('source_revision') == revision,
        'Mixed capture sources',
    )
    require(
        metadata.get('script_sha256') == manifest.get('script_sha256'),
        'Mixed walkthrough scripts',
    )
    require(
        metadata.get('image') == image.name and metadata.get('image_sha256') == sha256(image),
        f'Image and metadata disagree: {name}',
    )
    pixels = image_size(image)
    require(
        pixels == SIZE
        and metadata.get('pixel_size') == SIZE
        and metadata.get('logical_size') == SIZE,
        f'Wrong image dimensions: {name}',
    )
    _check_scene_state(scene, metadata, workflow, reference_kind)
    _check_highlights(metadata)
    return metadata


def _check_coverage(captured: list[dict], workflow: str, reference_kind: str) -> None:
    # A group capture shows a few conditional groups, not every page of a project.
    if reference_kind == 'groups':
        require(any(s.get('layout', {}).get('highlights') for s in captured), 'No group captured')
        return
    if workflow == 'tutorial':
        assistant = any(s['id'].startswith('assistant-') for s in captured)
        if assistant:
            names: tuple[str, ...] = ('assistant-fitted',)
        elif reference_kind == 'simulation':
            names = ('calculated', 'report')
        else:
            names = ('stage-1-fit', 'report')
        for name in names:
            require(any(s['id'] == name for s in captured), f'Missing tutorial checkpoint: {name}')
        return
    checkpoints = (
        [
            '01-home',
            '02-project-start',
            '03-project-details',
            '04-project-created',
            '06-structure-import',
            '07-structure-loaded',
            '09-experiment-import',
            '10-experiment-loaded',
        ]
        if workflow == 'creation'
        else [reference_kind + '-experiment-before']
    )
    for name in checkpoints:
        require(any(s['id'] == name for s in captured), f'Missing workflow checkpoint: {name}')
    for page in PAGES:
        scenes = [s for s in captured if s.get('page') == page and s.get('sidebar')]
        require(bool(scenes), f'No sidebar captures for {page}')
        enabled = {
            t['label'] for t in scenes[0]['layout']['state']['sidebar_tabs'] if t['enabled']
        }
        shown = [s['sidebar'] for s in scenes]
        require(
            set(shown) == enabled and len(shown) == len(enabled),
            f'Incomplete sidebar coverage for {page}',
        )


def validate_bundle(
    root: Path, *, workflow: str = 'creation', groups: bool = False
) -> tuple[dict, list[dict]]:
    manifest = read_json(root / 'manifest.json')
    reference_kind = _check_identity(root, manifest, workflow, groups=groups)
    raw_inputs = False if workflow == 'tutorial' else _check_inputs(root, manifest)
    _check_actions(
        manifest,
        workflow,
        raw_inputs=raw_inputs,
        groups=groups,
        simulation=reference_kind == 'simulation',
    )
    captured = []
    ids = set()
    for scene in manifest.get('scenes', []):
        name = scene.get('id')
        require(isinstance(name, str) and name not in ids, 'Duplicate or missing scene id')
        ids.add(name)
        require(scene.get('status') in {'captured', 'skipped'}, 'Invalid scene status')
        if scene['status'] == 'skipped':
            continue
        metadata = _scene_metadata(root, manifest, scene, workflow, reference_kind)
        captured.append({**scene, 'layout': metadata})
    _check_coverage(captured, workflow, reference_kind)
    return manifest, captured


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bundle', type=Path)
    parser.add_argument(
        '--workflow', choices=['creation', 'reference', 'tutorial'], default='creation'
    )
    parser.add_argument('--groups', action='store_true', help='A capture of conditional groups')
    args = parser.parse_args()
    manifest, scenes = validate_bundle(args.bundle, workflow=args.workflow, groups=args.groups)
    print(
        json.dumps(
            {
                'status': 'PASS',
                'source': manifest['source_revision'],
                'scenes': [s['id'] for s in scenes],
            },
            indent=2,
        )
    )


if __name__ == '__main__':
    main()
