# SPDX-License-Identifier: BSD-3-Clause
"""Wait until this run holds the crysta SDK artifact of one platform (edi ADR-0083).

    python3 tools/ci/crysta_sdk_wait.py ARTIFACT PLATFORM
    python3 tools/ci/crysta_sdk_wait.py --job ARTIFACT JOB

A job that builds against the SDK waits for its own platform's artifact only, so the Linux jobs
start when the Linux SDK is ready however long another platform takes. The artifact comes from the
`crysta-sdk / resolve` job on a cache hit or from `crysta-sdk / crysta SDK · <platform>` after a
build. It refuses when the job that should hand it on ended without it, and after a deadline.
`--job` waits the same way for an artifact one named job of the run hands on, such as the native
build of `native · Linux`.
"""

from __future__ import annotations

import http.client
import json
import os
import sys
import time
import urllib.error
import urllib.request

DEADLINE = 4 * 3600  # an SDK build's own timeout and its queue
PAUSE = 15
GRACE = 180
TRIES, BACKOFF = 6, 6  # 6, 12, 24, 48, 96 s between six tries
RATE_BUDGET = 3600  # GitHub's primary limit resets within the hour
# A read that may succeed when tried again: a network failure, a timeout, a response broken off
TRANSIENT = (
    urllib.error.URLError,
    http.client.HTTPException,
    TimeoutError,
    ConnectionError,
    OSError,
    ValueError,
)


class ReadError(Exception):
    """GitHub's API could not be read; the message says how."""


def throttled(error: urllib.error.HTTPError, untimed: int) -> tuple[int | None, bool]:
    """How long GitHub asks a rate-limited caller to wait, and whether GitHub gave that time.

    GitHub's own timing comes first: `Retry-After`, or the primary limit's reset once no request is
    left. Without it, a 429, or a 403 whose body names a rate limit (a secondary limit), waits a
    minute doubled for each such limit before it (`untimed`). (None, False): no rate limit. A body
    that breaks off raises, and the caller retries it as a transient failure.
    """
    if error.code not in {403, 429}:
        return None, False
    headers = error.headers or {}
    names = ('Retry-After', 'X-RateLimit-Remaining', 'X-RateLimit-Reset')
    after, left, reset = (headers.get(name) or '' for name in names)
    if after.isdigit():
        return int(after), True
    if left == '0' and reset.isdigit():
        return max(1, int(reset) - int(time.time()) + 1), True
    if error.code == 429 or 'rate limit' in error.read().decode('utf-8', 'replace').lower():
        return 60 * 2**untimed, False
    return None, False


def api(path: str) -> dict:
    """One read of GitHub's REST API with the job's token.

    A rate limit waits as long as GitHub says (within RATE_BUDGET); a server error, a network
    failure or a response that breaks off is tried again after a growing pause, TRIES times; any
    other refusal, such as a 403 for a missing permission or a 404, ends the read at once.
    ReadError says which.
    """
    url = f'{os.environ.get("GITHUB_API_URL", "https://api.github.com")}/{path}'
    request = urllib.request.Request(url)  # noqa: S310 - GitHub's API over https
    request.add_header('Authorization', f'Bearer {os.environ["GH_TOKEN"]}')
    request.add_header('Accept', 'application/vnd.github+json')
    deadline, failures, untimed = time.monotonic() + RATE_BUDGET, 0, 0
    while True:
        try:
            with urllib.request.urlopen(request, timeout=60) as answer:  # noqa: S310 - GitHub's API
                return json.load(answer)
        except urllib.error.HTTPError as error:
            try:
                wait, timed = throttled(error, untimed)
            except TRANSIENT:
                wait, timed, why = None, False, f'HTTP {error.code} with a broken-off body'
            else:
                why = ''
            if wait is not None:
                untimed = 0 if timed else untimed + 1
                if time.monotonic() + wait > deadline:
                    raise ReadError(f'GitHub rate-limited {path} past {RATE_BUDGET} s') from None
                print(
                    f'crysta SDK: GitHub rate-limits this read; waiting {wait} s', file=sys.stderr
                )
                time.sleep(wait)
                continue
            if error.code < 500 and not why:
                raise ReadError(
                    f'GitHub refused {path}: HTTP {error.code} {error.reason}'
                ) from None
            why = why or f'HTTP {error.code}'
        except TRANSIENT as error:
            why = type(error).__name__
        failures += 1
        if failures == TRIES:
            raise ReadError(f'GitHub could not be read after {TRIES} tries ({why})')
        pause = BACKOFF * 2 ** (failures - 1)
        print(f'crysta SDK: GitHub answered {why}; trying again in {pause} s', file=sys.stderr)
        time.sleep(pause)


def jobs(run: str) -> list[dict]:
    """The latest attempt of every job of this run."""
    found, page = [], 1
    while True:
        listed = api(
            f'repos/{os.environ["GITHUB_REPOSITORY"]}/actions/runs/{run}/jobs?filter=latest&per_page=100&page={page}'
        )
        found += listed.get('jobs') or []
        if len(found) >= listed.get('total_count', 0) or not listed.get('jobs'):
            return found
        page += 1


def grace(clock: dict, key: str) -> bool:
    """Whether `key`'s condition has held longer than GRACE since it was first seen."""
    clock.setdefault(key, time.monotonic())
    return time.monotonic() - clock[key] > GRACE


def sdk_state(run: str, platform: str, clock: dict, *, listed: bool) -> tuple[str, str]:
    """('ready' | 'wait' | 'refuse', why) for one platform's SDK.

    It is handed on by its build job when the platform has one, else by the resolve job. A failed
    or cancelled producer refuses at once, whatever is listed; a listed artifact counts once its
    producer succeeded; a producer that succeeded with nothing listed has GRACE for the listing.
    """
    named = {job.get('name'): job for job in jobs(run)}
    resolve = named.get('crysta-sdk / resolve') or {}
    build = named.get(f'crysta-sdk / crysta SDK · {platform}') or {}
    for job in (resolve, build):
        if job.get('status') == 'completed' and job.get('conclusion') != 'success':
            return 'refuse', f'{job.get("name")} ended {job.get("conclusion")}'
    producer = build or resolve
    if producer.get('status') != 'completed':
        return 'wait', ''
    if listed:
        return 'ready', ''
    if grace(clock, producer.get('name', '')):
        return 'refuse', f'{producer.get("name")} ended without handing on the SDK'
    return 'wait', ''  # the listing, or a build job just started, may still come


def job_state(run: str, name: str, clock: dict, *, listed: bool) -> tuple[str, str]:
    """('ready' | 'wait' | 'refuse', why) for an artifact one named job hands on mid-job."""
    if listed:
        return 'ready', ''  # it uploads before its own tests; the download retries cover the lag
    job = {j.get('name'): j for j in jobs(run)}.get(name) or {}
    if job.get('status') != 'completed':
        return 'wait', ''
    if job.get('conclusion') != 'success':
        return 'refuse', f'{name} ended {job.get("conclusion")}'
    return ('refuse', f'{name} ended without it') if grace(clock, name) else ('wait', '')


def main(argv: list[str]) -> int:
    job = argv[1:] if argv[:1] == ['--job'] else []
    if len(argv) != 2 + (len(job) > 0):
        print(__doc__, file=sys.stderr)
        return 2
    artifact, producer = job or argv
    run, started, clock = os.environ['GITHUB_RUN_ID'], time.monotonic(), {}
    path = f'repos/{os.environ["GITHUB_REPOSITORY"]}/actions/runs/{run}/artifacts?name={artifact}'
    state = job_state if job else sdk_state
    while True:
        listed = api(path).get('total_count', 0) > 0
        now, why = state(run, producer, clock, listed=listed)
        if now == 'ready':
            print(f'crysta SDK: {artifact} is ready after {time.monotonic() - started:.0f} s')
            return 0
        if now == 'refuse':
            print(f'crysta SDK: {artifact} will not come: {why}', file=sys.stderr)
            return 1
        if time.monotonic() - started > DEADLINE:
            print(f'crysta SDK: {artifact} did not come within {DEADLINE} s', file=sys.stderr)
            return 1
        time.sleep(PAUSE)


if __name__ == '__main__':
    try:
        raise SystemExit(main(sys.argv[1:]))
    except ReadError as failure:
        print(f'crysta SDK: {failure}', file=sys.stderr)
        raise SystemExit(1) from None
