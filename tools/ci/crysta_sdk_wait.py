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


def ended_without(run: str, platform: str, alone: dict) -> str:
    """Why the SDK can no longer come ('' while it can); `alone` times a lone resolve."""
    named = {job.get('name'): job for job in jobs(run)}
    resolve = named.get('crysta-sdk / resolve') or {}
    build = named.get(f'crysta-sdk / crysta SDK · {platform}') or {}
    for job in (resolve, build):
        if job.get('status') == 'completed' and job.get('conclusion') != 'success':
            return f'{job.get("name")} ended {job.get("conclusion")}'
    if resolve.get('status') == 'completed' and build.get('status') == 'completed':
        return 'both jobs ended and neither handed the SDK on'
    if resolve.get('status') == 'completed' and not build:  # a build job appears within seconds
        alone.setdefault('since', time.monotonic())
        if time.monotonic() - alone['since'] > GRACE:
            return 'the resolve job ended without the SDK and no build job started'
    return ''


def handed_on(run: str, platform: str) -> bool:
    """Whether the job handing on the SDK finished: its build job, else the resolve job.

    An artifact is listed a moment before it can be downloaded; its job ends after the upload.
    """
    named = {job.get('name'): job for job in jobs(run)}
    job = (
        named.get(f'crysta-sdk / crysta SDK · {platform}')
        or named.get('crysta-sdk / resolve')
        or {}
    )
    return (job.get('status'), job.get('conclusion')) == ('completed', 'success')


def ended_job(run: str, name: str, alone: dict) -> str:
    """Why `name`'s artifact can no longer come: the job failed, or ended without it."""
    job = {j.get('name'): j for j in jobs(run)}.get(name) or {}
    if job.get('status') != 'completed':
        return ''
    if job.get('conclusion') != 'success':
        return f'{name} ended {job.get("conclusion")}'
    alone.setdefault('since', time.monotonic())  # an upload is listed a moment after its job ends
    return f'{name} ended without it' if time.monotonic() - alone['since'] > GRACE else ''


def main(argv: list[str]) -> int:
    job = argv[1:] if argv[:1] == ['--job'] else []
    if len(argv) != 2 + (len(job) > 0):
        print(__doc__, file=sys.stderr)
        return 2
    artifact, platform = job or argv
    run, started, alone = os.environ['GITHUB_RUN_ID'], time.monotonic(), {}
    path = f'repos/{os.environ["GITHUB_REPOSITORY"]}/actions/runs/{run}/artifacts?name={artifact}'
    while True:
        if api(path).get('total_count', 0) > 0 and (job or handed_on(run, platform)):
            print(f'crysta SDK: {artifact} is ready after {time.monotonic() - started:.0f} s')
            return 0
        if why := (
            ended_job(run, platform, alone) if job else ended_without(run, platform, alone)
        ):
            # The artifact can land a moment after its job reports completion.
            if api(path).get('total_count', 0) > 0:
                continue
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
