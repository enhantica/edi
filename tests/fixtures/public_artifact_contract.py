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

# Test results, logs, screenshots and captures: the folder, the days kept, what it holds and who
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
}


def reviewed_evidence(filename, name, upload):
    """Say whether the upload is a listed one, as listed, behind the check of what it stores."""
    options = artifact_options(upload)
    entry = EVIDENCE.get((filename, name, options.get('name')))
    return (
        entry is not None
        and upload.get('uses') == STORE_ACTION
        and not upload['with'].get('ccache')
        and (options.get('path'), str(upload['with'].get('retention-days'))) == entry[:2]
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
