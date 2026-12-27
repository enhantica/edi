# SPDX-License-Identifier: BSD-3-Clause
"""EasyDiffraction's data collection and tutorials: list them and download what you name.

A collection is plain files behind one base URL or folder with an ``index.json`` at its root
(ADR-0068). The core reads the index, resolves names and listing numbers, falls back between
locations, checks every file's size and digest, and decides where it goes and how a project
archive is unpacked (ADR-0075). This module only reads URLs and prints.
"""

from __future__ import annotations

import os as _os
import time as _time
import urllib.error as _error
import urllib.request as _request
from http.client import HTTPException as _HTTPException
from pathlib import Path as _Path

from edi._edi import Project as _Project
from edi._edi import (
    _collection_defaults,
    _collection_download,
    _collection_entries,
    _collection_fetch,
    _collection_find,
    _collection_listing,
    _collection_read_index,
    _collection_resolve,
    _collection_search,
    _fill_linked_data,
)

# EasyDiffraction's collection: one source, two locations in order; a request uses the first and
# falls back to the next only when it cannot be reached (ADR-0068).
# Both defaults come from the core, so every interface reads the same places.
_SOURCES, DEFAULT_TUTORIALS = _collection_defaults()
DEFAULT_SOURCES = tuple(_SOURCES)
DEFAULT_SOURCE = DEFAULT_SOURCES[0]
_FIELDS = frozenset({
    'id',
    'name',
    'formula',
    'elements',
    'space_group',
    'radiation',
    'technique',
    'instrument',
})


# A linked file is asked for again after these many seconds when its server refuses for a moment or
# the connection breaks off: a published address answers 429 or 503 now and then, which ended a
# fit.
_PAUSES = (1, 3, 6)
_LONGEST_PAUSE = 10
_MOMENTARY = frozenset({429, 500, 502, 503, 504})
_BROKEN_OFF = (ConnectionResetError, ConnectionAbortedError, BrokenPipeError)
_sleep = _time.sleep


def _patiently(read: object) -> object:
    """What ``read``, one whole web request, returns, asked up to three times more.

    Only a momentary refusal or a connection that broke off is tried again: without a network, or
    with a server that never answers, each try would only add to the wait. The server's
    ``Retry-After`` lengthens a pause, up to ``_LONGEST_PAUSE`` seconds. The last failure is
    raised.
    """
    for pause in _PAUSES:
        named = ''
        try:
            return read()
        except _error.HTTPError as problem:
            if problem.code not in _MOMENTARY:
                raise
            named = (problem.headers.get('Retry-After') or '').strip()
            problem.close()
        except _error.URLError as problem:
            if not isinstance(problem.reason, _BROKEN_OFF):
                raise
        except ConnectionError:
            pass
        _sleep(min(max(pause, int(named)), _LONGEST_PAUSE) if named.isdecimal() else pause)
    return read()


def _read_piece(answer: object, size: int) -> bytes:
    """Up to ``size`` bytes of a web answer; ConnectionError when it ends before its length."""
    try:
        piece = answer.read(size)
    except _HTTPException as problem:
        raise ConnectionError(f'the answer broke off ({problem})') from problem
    missing = getattr(answer, 'length', None)
    if len(piece) < size and missing:
        raise ConnectionError(f'the answer broke off {missing} bytes before its end')
    return piece


def _read_bounded(url: str, limit: int) -> bytes | None:
    """The body at ``url`` (http(s), a path or ``file://``); ``None`` past ``limit`` bytes.

    Never more than one byte past ``limit`` is read, and a local file's size is checked first.
    """
    if url.startswith(('http://', 'https://')):
        with _request.urlopen(url, timeout=30) as answer:  # noqa: S310 - http(s) only
            body = answer.read(limit + 1)
    else:
        local = _Path(url.removeprefix('file://'))
        if local.stat().st_size > limit:
            return None
        with local.open('rb') as source:
            body = source.read(limit + 1)
    return None if len(body) > limit else body


def _transport(url: str, limit: int) -> tuple[bytes | None, str, bool]:
    """Read one URL or file for the core: its bytes, or why not and whether it was an outage.

    A server error (5xx), a transport failure or a missing local folder is an outage, after which
    the core tries the next location; a 404 or a refusal is an answer. A body longer than
    ``limit`` bytes is refused.
    """
    try:
        body = _read_bounded(url, limit)
    except _error.HTTPError as problem:
        return None, f'{url} answered {problem.code}', problem.code >= 500
    except (_error.URLError, TimeoutError, ConnectionError, FileNotFoundError) as problem:
        return None, f'{url}: {problem}', True
    except OSError as problem:
        return None, f'{url}: {problem}', False
    if body is None:
        return None, f'{url} is longer than the {limit} bytes expected', False
    return body, '', False


def _range_transport(url: str, first: int, last: int) -> tuple[bytes | None, int, str, str, bool]:
    """Read bytes ``first`` to ``last`` of a web file for the core's block reads.

    Answers the bytes with the status and ``Content-Range``, which the core checks against the
    range asked; or no bytes, why not and whether it was an outage. Never more than one byte past
    the range is read, so a host that ignores the range costs one block.
    """
    if not url.startswith(('http://', 'https://')):
        return None, 0, '', f'{url} is not a web address', False
    asked = _request.Request(url, headers={'Range': f'bytes={first}-{last}'})  # noqa: S310 - http(s) only

    def read() -> tuple[bytes, int, str, str, bool]:
        with _request.urlopen(asked, timeout=30) as answer:  # noqa: S310 - http(s) only
            body = _read_piece(answer, last - first + 2)
            return body, answer.status, answer.headers.get('Content-Range', ''), '', False

    try:
        return _patiently(read)
    except _error.HTTPError as problem:
        return None, problem.code, '', f'{url} answered {problem.code}', problem.code >= 500
    except (_error.URLError, TimeoutError, ConnectionError) as problem:
        return None, 0, '', f'{url}: {problem}', True
    except OSError as problem:
        return None, 0, '', f'{url}: {problem}', False


def _copy_bounded(read: object, path: str, limit: int) -> int | None:
    """Write what ``read`` gives to ``path`` a MiB at a time; ``None`` past ``limit`` bytes."""
    written = 0
    with _Path(path).open('wb') as out:
        while piece := read(1 << 20):
            written += len(piece)
            if written > limit:
                return None
            out.write(piece)
    return written


def _file_transport(url: str, path: str, limit: int) -> tuple[int | None, str, bool]:
    """Write the file at ``url`` to ``path`` as it arrives, for a whole read of a large file.

    Answers how many bytes were written, or none, why not and whether it was an outage. A body
    longer than ``limit`` bytes, the size its link records, stops the transfer.
    """

    def read() -> int | None:
        with _request.urlopen(url, timeout=60) as source:  # noqa: S310 - http(s) only
            return _copy_bounded(lambda size: _read_piece(source, size), path, limit)

    try:
        if url.startswith(('http://', 'https://')):
            written = _patiently(read)  # each try writes the file from its beginning
        else:
            with _Path(url.removeprefix('file://')).open('rb') as source:
                written = _copy_bounded(source.read, path, limit)
    except _error.HTTPError as problem:
        return None, f'{url} answered {problem.code}', problem.code >= 500
    except (_error.URLError, TimeoutError, ConnectionError, FileNotFoundError) as problem:
        return None, f'{url}: {problem}', True
    except (OSError, ValueError) as problem:
        return None, f'{url}: {problem}', False
    if written is None:
        return None, f'{url} is longer than the {limit} bytes its link records', False
    return written, '', False


def _reached(call: object, *args: object, **kwargs: object) -> object:
    """Run a core read, turning 'no location could be reached' into ConnectionError."""
    try:
        return call(*args, **kwargs)
    except RuntimeError as problem:
        raise ConnectionError(str(problem)) from None


class LinkedDataUnavailableError(ConnectionError, RuntimeError):
    """Linked data a fit needs is neither in the data cache nor reachable.

    A ConnectionError like every collection read, and a RuntimeError like the fit's other refusals.
    """


def _fill_linked(project: object) -> None:
    """Read a project's linked collection data before a fit (edi ADR-0130).

    Each file comes from the cache the app and command line share, else it is downloaded once
    from ``EDI_COLLECTION`` or EasyDiffraction's collection and checked against its digest.
    """
    if not isinstance(project, _Project):
        return  # only a loaded core project carries links
    given = _os.environ.get('EDI_COLLECTION')
    sources = [given] if given else list(DEFAULT_SOURCES)
    try:
        _fill_linked_data(project, sources, _transport, _range_transport, _file_transport)
    except RuntimeError as problem:
        raise LinkedDataUnavailableError(str(problem)) from None


class Collection:
    """The entries of one collection, read from its ``index.json``.

    ``source`` is the folder or base URL the index came from. ``entries`` lists every entry as a
    dict with ``id``, ``kind`` (``structure``, ``experiment``, ``data`` or ``project``, or
    ``tutorial`` in the tutorials index), ``name``, ``description``, ``formula``, ``elements``,
    ``space_group``, ``cell``, ``radiation``, ``technique``, ``instrument``, ``facility``,
    ``source``, ``structures`` (the ids of an experiment's linked structures) and ``files`` (each
    with ``path``, ``format``, ``sha256`` and ``bytes``).
    """

    def __init__(self, source: str | tuple[str, ...] | list[str], text: str) -> None:
        # One source may have several locations, tried in order when one cannot be reached.
        self._sources = (source,) if isinstance(source, str) else tuple(source)
        self._source = self._sources[0] if self._sources else ''
        self._text = text
        self._entries = _collection_entries(text)

    @property
    def source(self) -> str:
        return self._source

    @property
    def entries(self) -> list[dict]:
        return list(self._entries)

    def find(self, entry_id: str) -> dict | None:
        """The entry with ``entry_id``, or None."""
        return _collection_find(self._text, entry_id)

    def search(self, kind: str, **fields: str) -> list[dict]:
        """The entries of ``kind`` matching the fields.

        The fields are ``id``, ``name``, ``formula``, ``elements``, ``space_group``,
        ``radiation``, ``technique`` and ``instrument``; an empty field does not filter.
        """
        unknown = set(fields) - _FIELDS
        if unknown:
            raise ValueError(f'unknown search fields: {sorted(unknown)}')
        return _collection_search(self._text, kind, {k: str(v) for k, v in fields.items()})

    def listing(self, kind: str = '') -> list[dict]:
        """The entries a listing shows, in its order; with ``kind``, those of that kind.

        An entry's number is its place, from 1, in the whole listing, ``listing()``.
        """
        return _collection_listing(self._text, kind)

    def resolve(self, name: int | str, kind: str = '') -> dict:
        """The entry an id or a listing number names; a number is for interactive use only.

        A number counts the entries of every kind, as ``list_data`` prints it, also with ``kind``.
        An entry that is not of ``kind`` is refused.
        """
        return _collection_resolve(self._text, str(name), kind)

    def fetch(self, entry_id: str, into: str | _os.PathLike) -> _Path:
        """Copy or download the entry's first file into the folder ``into``.

        Returns the written path; the size and sha256 the index records are checked.
        """
        if self.find(entry_id) is None:
            raise ValueError(f'no entry {entry_id!r} in {self._source}')
        path = _reached(
            _collection_fetch,
            list(self._sources or ('',)),
            self._text,
            entry_id,
            str(into),
            _transport,
        )
        return _Path(path)

    def download(
        self,
        name: int | str,
        destination: str | _os.PathLike,
        *,
        kind: str = '',
        file_format: str = '',
        overwrite: bool = False,
    ) -> str:
        """Download the entry an id or listing number names (see ``resolve``) into ``destination``.

        A project archive is unpacked into its own folder, whose path is returned; any other file
        is returned as written. A file already there that matches the index is kept unless
        ``overwrite``.
        """
        return _reached(
            _collection_download,
            list(self._sources),
            self._text,
            str(name),
            kind,
            file_format,
            str(destination),
            overwrite,
            _transport,
        )


def load_collection(source: str | _os.PathLike | None = None) -> Collection:
    """Read a collection's ``index.json`` from a folder, a base URL or the text of an index.

    Without ``source`` the ``EDI_COLLECTION`` environment variable, else EasyDiffraction's
    collection on GitHub, is read.
    """
    if source is None:
        given = _os.environ.get('EDI_COLLECTION')
        sources: tuple[str, ...] = (given,) if given else DEFAULT_SOURCES
    else:
        sources = (str(source),)
    if len(sources) == 1 and sources[0].lstrip().startswith('{'):
        return Collection('', sources[0])
    # The location that answered first stays first for the files, the others remain its fallbacks.
    text, ordered = _reached(_collection_read_index, list(sources), _transport)
    return Collection(tuple(ordered), text)


def _tutorials(source: str | _os.PathLike | None) -> Collection:
    given = source if source is not None else _os.environ.get('EDI_TUTORIALS', DEFAULT_TUTORIALS)
    return load_collection(given)


def _table(rows: list[tuple[str, ...]], header: tuple[str, ...]) -> None:
    # An empty listing still prints its header.
    widths = [max([len(header[i]), *(len(row[i]) for row in rows)]) for i in range(len(header))]
    for row in (header, *rows):
        print(
            '  '.join(cell.ljust(width) for cell, width in zip(row, widths, strict=True)).rstrip()
        )


def list_data(kind: str = '', *, source: str | _os.PathLike | None = None) -> None:
    """Print the collection's entries, numbered, with their kind, format and name.

    ``kind`` keeps one kind: ``structure``, ``experiment``, ``data`` or ``project``. An entry has
    the same number with and without ``kind``, the one ``download_data`` takes.
    """
    entries = load_collection(source).listing()
    rows = [
        (str(n), e['id'], e['kind'], e['files'][0]['format'], e['name'] or e['description'])
        for n, e in enumerate(entries, 1)
        if kind in {'', e['kind']}
    ]
    _table(rows, ('#', 'id', 'kind', 'format', 'name'))


def download_data(
    name: int | str,
    destination: str | _os.PathLike = 'data',
    *,
    overwrite: bool = False,
    source: str | _os.PathLike | None = None,
) -> str:
    """Download a collection entry by its id, or by its number in ``list_data()``.

    Returns the downloaded file, or for a project archive the folder it was unpacked into. Use the
    id in saved code; a number is the row of a listing. The size and SHA-256 the index records
    are checked, and the mirror is used when GitHub cannot be reached.
    """
    path = load_collection(source).download(name, destination, overwrite=overwrite)
    print(f'Data {name!r} is at {path}')
    return path


def list_tutorials(*, source: str | _os.PathLike | None = None) -> None:
    """Print the published tutorials, numbered, with their titles."""
    entries = _tutorials(source).listing()
    rows = [
        (str(n), e['id'], e['name']) for n, e in enumerate(entries, 1) if e['kind'] == 'tutorial'
    ]
    _table(rows, ('#', 'id', 'title'))


def download_tutorial(
    name: int | str,
    destination: str | _os.PathLike = 'tutorials',
    *,
    file_format: str = 'ipynb',
    overwrite: bool = False,
    source: str | _os.PathLike | None = None,
) -> str:
    """Download a tutorial by id or by its number in ``list_tutorials()``, as ``ipynb`` or ``py``.

    Returns the downloaded file. Run its first cell to get the tutorial's data.
    """
    if file_format not in {'ipynb', 'py'}:
        raise ValueError(f"file_format must be 'ipynb' or 'py', not {file_format!r}")
    path = _tutorials(source).download(
        name, destination, kind='tutorial', file_format=file_format, overwrite=overwrite
    )
    print(f'Tutorial {name!r} is at {path}')
    return path


def download_all_tutorials(
    destination: str | _os.PathLike = 'tutorials',
    *,
    file_format: str = 'ipynb',
    overwrite: bool = False,
    source: str | _os.PathLike | None = None,
) -> list[str]:
    """Download every published tutorial; returns the files in listing order."""
    tutorials = _tutorials(source)
    return [
        tutorials.download(
            entry['id'], destination, kind='tutorial', file_format=file_format, overwrite=overwrite
        )
        for entry in tutorials.listing('tutorial')
    ]


__all__ = [
    'Collection',
    'download_all_tutorials',
    'download_data',
    'download_tutorial',
    'list_data',
    'list_tutorials',
    'load_collection',
]
