"""A local collection with the one example that an observer opens (ADR-0068)."""

import json
import os
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from tools.data.build_collection import entries_of

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = 'pd-neut-cwl_cosio-d20'


def example_environment(folder, example=EXAMPLE):
    """The environment in which the observer finds the example here and nothing on the network."""
    collection = folder / 'example-collection'
    if not (collection / 'index.json').is_file():
        (collection / 'projects').mkdir(parents=True)
        source = ROOT / 'docs/user/cli' / example / 'project'
        with ZipFile(collection / 'projects' / f'{example}.zip', 'w', ZIP_DEFLATED) as zipped:
            for file in sorted(source.rglob('*')):
                if file.is_file():
                    zipped.write(file, Path(example) / file.relative_to(source))
        (collection / 'index.json').write_text(
            json.dumps({'schema': 'edi-data-index/1', 'entries': entries_of(collection)}),
            encoding='utf-8',
        )
    absent = (folder / 'no-such-source').as_uri()
    return {
        **os.environ,
        'EDI_ONLINE_SOURCES': f'cod={absent};easydiffraction={collection.as_uri()}',
        'XDG_CACHE_HOME': str(folder / 'cache'),
    }
