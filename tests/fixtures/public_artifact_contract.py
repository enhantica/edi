"""Exact published delivery and shared-SDK producer boundaries."""

from tests.fixtures.e09_t75_workflow import STORE_ACTION, artifact_options

CRYSTA_SDK_ARTIFACT = 'edi-crysta-sdk-${{ matrix.platform }}'
NATIVE_PRODUCERS = ('native-linux', 'native-macos', 'native-windows')

# Calendar routes are the published v2026.11.14 contract (ADRs 0071/0072).
# Native and SDK transport extend those routes under ADR 0083.
ROUTES = {
    **{
        ('ci.yml', platform, 'edi-native-${{ env.PLATFORM_SDK }}'): (
            {'build/edi-native-artifact'},
            ('pixi run core-build', 'tools/ci/edi_native.py pack --out build/edi-native-artifact'),
        )
        for platform in NATIVE_PRODUCERS
    },
    ('crysta-sdk.yml', 'build', CRYSTA_SDK_ARTIFACT): (
        {'crysta-sdk-archives'},
        ('crysta_sdk_record.py show --archives crysta-sdk-archives',),
    ),
    ('crysta-sdk.yml', 'compiled', CRYSTA_SDK_ARTIFACT): (
        {'crysta-sdk-archives'},
        ('crysta_sdk_record.py show --archives crysta-sdk-archives',),
    ),
    ('ci.yml', 'docs', 'docs-site-${{ github.run_attempt }}'): (
        {'website/_build'},
        ('pixi run site-build --require-outputs',),
    ),
    ('ci.yml', 'wheel-linux', 'tutorial-wheel-${{ github.run_attempt }}'): (
        {'build/installer/easydiffraction-*.whl'},
        ('tools/installer/build.py --cli-only', '--work build/installer'),
    ),
    ('ci.yml', 'wheelhouse-linux', 'tutorial-wheelhouse-${{ github.run_attempt }}'): (
        {'wheelhouse'},
        ('pip download --only-binary=:all:', '--dest wheelhouse ipykernel nbclient'),
    ),
    **{
        (
            'ci.yml',
            platform,
            '${{ steps.moc.outputs.artifact }}',
        ): ({'build/moc-artifact'}, ('tools/ci/moc_artifact.py pack',))
        for platform in ('build-linux', 'build-macos', 'build-windows')
    },
    **{
        (
            'ci.yml',
            platform,
            'edi-app-test-${{ env.APP_PLATFORM }}-${{ steps.app-artifact.outputs.attempt }}',
        ): ({'build/edi-app-artifact'}, ('tools/ci/app_test_artifact.py pack',))
        for platform in ('build-linux', 'build-macos')
    },
    (
        'ci.yml',
        'build-windows',
        'edi-app-test-Windows-${{ steps.windows-build.outputs.app_attempt }}',
    ): (
        {'build/edi-windows-app-artifact'},
        ('tools/ci/windows_app_artifact.py', 'tools/ci/app-windows-build.py'),
    ),
    **{
        ('crysta-archives.yml', 'resolve', f'edi-crysta-sdk-{platform}'): (
            {f'archives/{platform}'},
            ('crysta_archives.py take --sha "$SHA" --archives archives',),
        )
        for platform in ('linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan')
    },
    ('installers.yml', 'installers', 'installer-${{ runner.os }}-${{ github.run_attempt }}'): (
        {'build/installer/delivery'},
        (
            'tools/installer/build.py',
            'offline-qualification.json',
            'qualification.json',
            'pack_components(',
        ),
    ),
    (
        'installers.yml',
        'installers',
        'installer-components-${{ runner.os }}-${{ github.run_attempt }}',
    ): (
        {'build/installer/components'},
        (
            'tools/installer/build.py',
            'package.py" package --kind online',
            "'--repository'",
            'pack_components(',
        ),
    ),
    (
        'installers.yml',
        'installers',
        'installer-check-${{ runner.os }}-${{ github.run_attempt }}',
    ): (
        {
            'build/installer/assistant-lifetime.xml',
            'build/installer/project-retirement.xml',
            'build/installer/test/*.log',
            'build/installer/test/*.json',
            'build/installer/test/smoke/**',
            'build/installer/online-test/*.log',
            'build/installer/online-test/*.json',
            'build/installer/online-test/smoke/**',
            'build/installer/online-assistant-test/*.log',
            'build/installer/online-assistant-test/*.json',
            'build/installer/online-assistant-test/smoke/**',
            'build/installer/online/installer.json',
            'build/installer/stage/bundle-audit.json',
            'build/installer/protocol/*.log',
            'build/installer/protocol/passed.json',
            'build/installer/package/installer.json',
        },
        (
            'check_process_lifetime.py',
            'project-retirement.xml',
            'tools/installer/package.py" test',
        ),
    ),
    ('installers.yml', 'qualify-release', 'qualified-release-plan-${{ github.run_attempt }}'): (
        {'release-plan'},
        ('tools/release/download_plan.py', '--run "$PREPARE_RUN" --output release-plan'),
    ),
    ('release-plan.yml', 'plan', 'release-plan-${{ github.run_attempt }}'): (
        {'release-plan'},
        ('tools/release/prepare.py --repo "$GITHUB_REPOSITORY" --output release-plan',),
    ),
    ('pages.yml', 'docs', 'pages-docs-${{ github.run_attempt }}'): (
        {'website/_build'},
        (
            'pixi run pages-check',
            'pixi run notebook-prepare',
            'pixi run --skip-deps notebooks-run',
            'pixi run site-build --require-outputs',
            'tools/ci/docs_release.py stamp website/_build',
        ),
    ),
    ('pages.yml', 'wasm', 'pages-webapp'): (
        {'build/wasm/site'},
        ('pixi run -e app wasm-toolchain', 'pixi run -e app --skip-deps wasm-build'),
    ),
    ('release-publish.yml', 'publish', 'offsite-${{ github.run_attempt }}'): (
        {'copies/offsite'},
        (
            'tools/release/promote.py',
            'tools/release/webapp_archive.py',
            'tools/release/distribution.py --publication publication --output copies',
        ),
    ),
}

# Uploads kept for a later job or for a person: the folder, the days kept, what it holds and who
# reads it. The store action checks every file for crysta's source lines right before it stores it.
STATIC_CAPTURE = 'static-capture-${{ env.APP_PLATFORM }}'
EVIDENCE = {
    ('ci.yml', 'app-inputs-linux', 'edi-app-inputs-Linux-onboarding-${{ github.run_attempt }}'): (
        *('build/onboarding-capture', '3'),
        'screenshots of the app and their manifest; read by the app tests of the same run',
    ),
    ('ci.yml', 'app-inputs-linux', 'edi-app-inputs-Linux-watchdog-${{ github.run_attempt }}'): (
        *('build/app/watchdog', '3'),
        'responsiveness traces, app logs and their input data; read by the same tests',
    ),
    ('ci.yml', 'static-linux', STATIC_CAPTURE): (
        *('build/static-capture', '7'),
        "the analyzers' output and compile commands on request; read by whoever splits the parts",
    ),
    ('ci.yml', 'static-macos', STATIC_CAPTURE): (
        *('build/static-capture', '7'),
        "the analyzers' output and compile commands on request; read by whoever splits the parts",
    ),
    ('ci.yml', 'build-linux', 'scan-probe-${{ github.sha }}-${{ github.run_attempt }}'): (
        *('build/scan-probe-kept', '1'),
        "the scan tests' observer and its receipt without crysta's file names; read by system",
    ),
    ('ci.yml', 'selector-receipt', 'selector-desktop-${{ github.run_attempt }}'): (
        (
            '${{ runner.temp }}/selector-desktop/receipt.json\n'
            '${{ runner.temp }}/selector-desktop/cmake/app/edi_app\n'
            '${{ runner.temp }}/selector-desktop/crysta-prefix/lib/crysta-runtime'
        ),
        '1',
        'the app and the runtime libraries it loads, as a release has them; read by selector',
    ),
    ('ci.yml', 'selector-receipt', 'selector-browser-${{ github.run_attempt }}'): (
        (
            '${{ runner.temp }}/selector-browser/receipt.json\n'
            '${{ runner.temp }}/selector-browser/cmake/app'
        ),
        '1',
        'the web app and the folder it is served from; read by selector in the same run',
    ),
    ('ci.yml', 'test-windows', 'app-windows-cases'): (
        *('build/app-windows/cases', '7'),
        'logs and crash dumps of the app cases; read by a person after a failure',
    ),
    (
        'isodistort.yml',
        'live',
        'isodistort-failing-${{ github.run_id }}-${{ github.run_attempt }}',
    ): (
        *('${{ runner.temp }}/crysta/build/isodistort/reference/retained', '14'),
        "the structure, crysta's results and the service's replies; read after a failure",
    ),
    ('release-publish.yml', 'publish', 'release-lessons'): (
        *('build/lessons', '30'),
        'the tutorial notebooks the website shows; read by the docs build',
    ),
    ('release-publish.yml', 'publish', 'smartscreen-submission'): (
        *('smartscreen-submission', '30'),
        'the text a person pastes into the submission form',
    ),
}
# A compiler cache: the store action reads each entry's diagnostics instead of its bytes.
COMPILER_CACHES = {
    ('crysta.yml', 'python-full-cache', '${{ steps.cache-artifact.outputs.name }}'): (
        *('${{ runner.temp }}/crysta-ccache', '1'),
        "crysta's compiled objects; read by the Python shards of the same run",
    ),
    (
        'crysta.yml',
        'python-observers-cache',
        '${{ steps.cache-artifact.outputs[matrix.part] }}',
    ): (
        *('${{ runner.temp }}/crysta-ccache', '1'),
        "crysta's compiled objects; read by the observer jobs of the same run",
    ),
}
# From jobs that never have crysta's source; tools/ci/source_publishers.py refuses this action in
# a job that has it.
WITHOUT_SOURCE = {
    ('installer-accessibility.yml', 'macos', 'installer-accessibility-macos'): (
        (
            '${{ runner.temp }}/a11y\n'
            '${{ runner.temp }}/a11y-no-components\n'
            '${{ runner.temp }}/a11y-this-commit\n'
            '${{ runner.temp }}/a11y-maintenance-*\n'
            '${{ runner.temp }}/a11y-no-assistant\n'
            '!${{ runner.temp }}/a11y*/a11y-client'
        ),
        '7',
        'installer logs, page pictures and crash reports; read by a person after a failure',
    ),
    ('installers.yml', 'installer-pages', 'installer-pages-${{ runner.os }}'): (
        *('build/installer/pages/pages\nbuild/installer/pages/*.log', '7'),
        'pictures of the installer pages; read by whoever asked for them',
    ),
    (
        'installers.yml',
        'macos-test-build-assessment',
        'macos-test-build-assessment-${{ github.run_attempt }}',
    ): (
        *('macos-test-build-assessment/', '7'),
        'the log of the signature check; read by a person after a failure',
    ),
    (
        'installers.yml',
        'macos-test-build-round-trip',
        'macos-test-build-evidence-${{ github.run_attempt }}',
    ): (
        *('macos-test-build-evidence/', '7'),
        "the update's log, the app's log and its window; read by a person after a failure",
    ),
}
# Uploads made only when their check failed.
AFTER_A_FAILURE = {
    'app-windows-cases': "${{ !cancelled() && steps.windows-cases.outcome == 'failure' }}",
    'installer-accessibility-macos': 'failure()',
}


def reviewed_evidence(filename, name, upload):
    """Say whether the upload is a listed one, as listed, behind the check of what it stores."""
    options = artifact_options(upload)
    key = filename, name, options.get('name')
    given = upload.get('with', {})
    if upload.get('uses') == STORE_ACTION:
        entry = (COMPILER_CACHES if given.get('ccache') else EVIDENCE).get(key)
    elif upload.get('uses') == 'actions/upload-artifact@v4':
        entry = WITHOUT_SOURCE.get(key)
    else:
        entry = None
    kept = options.get('path', '').strip(), str(given.get('retention-days'))
    needed = AFTER_A_FAILURE.get(options.get('name'))
    return (
        entry is not None and kept == entry[:2] and (needed is None or upload.get('if') == needed)
    )


def enabled(step):
    return str(step.get('continue-on-error', 'false')).lower() != 'true' and step.get('if') in {
        None,
        'success()',
        '${{ success() }}',
        "steps.cache.outputs.cache-hit != 'true'",
    }


def reviewed_delivery(filename, name, job, upload):
    options = artifact_options(upload)
    key = filename, name, options.get('name')
    if key not in ROUTES:
        return False
    paths, proofs = ROUTES[key]
    if set(options.get('path', '').splitlines()) != paths:
        return False
    condition = upload.get('if')
    ordinary = condition in {None, 'success()', '${{ success() }}'}
    if filename == 'crysta-archives.yml':
        platform = options['name'].removeprefix('edi-crysta-sdk-')
        ordinary = condition == f"contains(format(' {{0}} ', inputs.platforms), ' {platform} ')"
    docs_handoff = key == ('ci.yml', 'docs', 'docs-site-${{ github.run_attempt }}')
    if docs_handoff:
        ordinary = condition == "${{ !cancelled() && steps.site.outcome == 'success' }}"
    producer = None
    if filename == 'ci.yml' and name in {'build-linux', 'build-macos', 'build-windows'}:
        producer = {
            'build/moc-artifact': 'moc',
            'build/edi-app-artifact': 'app-artifact',
            'build/edi-windows-app-artifact': 'windows-build',
        }.get(next(iter(paths)))
        if producer:
            ordinary = (
                upload.get('uses') == STORE_ACTION
                and upload['with'].get('if-no-files-found') == 'error'
                and condition
                == '${{ !cancelled() && steps.' + producer + ".outcome == 'success' }}"
            )
    diagnostic = upload.get('if') == 'always()' and options['name'].startswith('installer-check-')
    if (
        not (ordinary or diagnostic)
        or str(upload.get('continue-on-error', 'false')).lower() == 'true'
    ):
        return False
    if sum(artifact_options(step).get('name') == options['name'] for step in job['steps']) != 1:
        return False
    before = job['steps'][: job['steps'].index(upload)]
    if producer:
        condition = {
            'moc': "${{ needs.changes.outputs.mode == 'full' && !cancelled()"
            " && steps.static-list.outcome == 'success' }}",
            'app-artifact': "${{ needs.changes.outputs.mode == 'full' && !cancelled()"
            " && steps.apphost.outcome == 'success' }}",
            'windows-build': "${{ !cancelled() && steps.app-source.outcome == 'success' }}",
        }[producer]
        before = [
            step
            for step in before
            if step.get('id') == producer
            and step.get('if') == condition
            and not step.get('continue-on-error')
        ]
        if len(before) != 1:
            return False
    else:
        before = [
            step
            for step in before
            if (
                enabled(step)
                or (
                    docs_handoff
                    and step.get('id') == 'site'
                    and not step.get('continue-on-error')
                    and step.get('if')
                    == (
                        "${{ env.NIGHTLY == 'true' && "
                        "(!cancelled() && steps.tutorials.outcome == 'success') }}"
                    )
                )
            )
            and (filename == 'crysta-sdk.yml' or 'cache-hit' not in str(step.get('if', '')))
        ]
    programs = [
        '\n'.join(
            line for line in step.get('run', '').splitlines() if not line.lstrip().startswith('#')
        )
        for step in before
    ]
    return all(
        any(proof in program for program in programs) for proof in proofs
    ) and job_admission(filename, name, job)


def job_admission(filename, name, job):
    if filename == 'ci.yml' and name in NATIVE_PRODUCERS:
        from tests.integration.py.test_e09_t75_native_workflow import (  # noqa: PLC0415 - avoid import cycle
            producer_boundary,
        )

        try:
            producer_boundary(
                job, checked=any(step.get('uses') == STORE_ACTION for step in job['steps'])
            )
        except AssertionError:
            return False
    if (filename, name) == ('installers.yml', 'qualify-release'):
        return job.get(
            'needs'
        ) == 'installers' and "needs.installers.result == 'success'" in job.get('if', '')
    if filename == 'release-publish.yml':
        terms = {term.strip() for term in job.get('if', '').split('&&')}
        return terms == {
            "github.ref == 'refs/heads/main'",
            "github.repository == 'enhantica/edi'",
            'github.event.pull_request.head.repo.fork == false',
        }
    return True
