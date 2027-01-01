"""Changes of the full routes' Linux steps after release 26.20, each with its ADR.

A replacement names the exact words before and after, so any other change to a step is noticed.
"""

ROUTES = 'ADR-0147: what runs when'
OUTCOMES = 'ADR-0147: every test has an outcome'

KNOWN_REDS = (
    '${{ !inputs.replay_app_from && (github.event_name != '
    "'pull_request' ||\n      github.event.pull_request.head.repo.full_name == "
    "github.repository) && 'tools.ci.known_reds' || '' }}"
)


def recorded(part, command):
    return {'command': [(command, f'python3 tools/ci/outcomes.py run {part} -- {command}')]}


APP_BUILD = 'Build the app host, the test runner and the image comparator'
NATIVE_BUILD = 'Build the native code once (core-build, then edi_tests in the same tree)'
BROWSER = 'pixi run --skip-deps wasm-parallel-check'
TWO_THREADS = 'The two-thread witness (ThreadSanitizer)'
LINUX_SYSTEM_MINUTES = 115  # 0e45d7b45, ADR-0147: preserve time for the seeded series.
MACOS_TEST_LIMIT = "${{ runner.os == 'macOS' && 30 || 360 }}"
MACOS_APP_TIER_LIMIT = "${{ runner.os == 'macOS' && 110 || 35 }}"

# Step limits in 0e45d7b45^, before ADR-0147's system job allowance. The seeded
# series has its own 15-minute limit (a1e284632). An unlisted step has no limit.
LINUX_STEP_LIMITS = {
    'build-linux': {
        APP_BUILD: 100,
        "List this platform's tests": 20,
        'Link the scan host for the system jobs': 30,
        "Link the selector's app": 15,
        'Check assistant UI witnesses before app artifact transfer': 3,
        "Generate the platform's moc files": 67,
        # 9ad9ad6a0: a pull request also runs the app's save, load, fit and export tests.
        'Save, load, fit, undo and export in the app': 30,
    },
    'build-webassembly': {
        'Add 16 GB of swap': 5,
        'Build the multithread kit and pack the site': 100,
        "List this platform's tests": 20,
    },
    'lint': {
        # 596b8a83d: the installer's page is measured on every change. Reading the package list
        # may take one of these minutes.
        "The installer's buttons and lists stand in line, also with a larger font": 3,
    },
    'native-linux': {
        NATIVE_BUILD: "${{ runner.os == 'Windows' && 150 || runner.os == 'Linux' && 80 || 74 }}",
    },
    'static-linux': {
        "Configure the app's build tree": 21,
        'Verify the generated moc files against the analyzer configuration': 67,
        'clang-tidy with the Clang Static Analyzer (zero findings)': 112,
        'cppcheck (zero findings)': 48,
    },
    'system': {
        'Fetch the pinned HDF5, zlib and HighFive sources': 10,
        # The app builders alone: a test that installs the toolchain itself has two minutes for it.
        'Install the WebAssembly toolchain for the app builders': 15,
        'Add 16 GB of swap for the browser app': 5,
        'Tests (declared group, system part)': (
            "${{ (env.SYSTEM_TIER == 'builders' || env.SYSTEM_TIER == 'system' "
            "&& runner.os == 'macOS') && 115 || 85 }}"
        ),
        'Seeded series (slow cadence)': 15,
    },
    'test-linux': {
        'Check assistant UI witnesses after app artifact transfer': 3,
        'C++ unit tests': MACOS_TEST_LIMIT,
        TWO_THREADS: 30,
        'Execute the CLI projects through python -m edi fit': MACOS_TEST_LIMIT,
        'Check assistant edits, controls and runtime lifetime': MACOS_TEST_LIMIT,
        # af6052d0e and 58a33ec37 cut these into more parts, so each has 30 minutes again
        # (ADR-0147).
        'Check the first project-load cases': 30,
        'Check the middle project-load cases': 30,
        'Check the remaining project-load cases': 30,
        'Check the project-load cases of this Linux night part': 30,
        "Check the assistant's interface": "${{ runner.os == 'macOS' && 205 || 30 }}",
        'Check the shown and sequence assistant interface cases on macOS': 205,
        'Check the slow shown Auto fit cases': 30,
        # 9ad9ad6a0: the night also runs the small test programs that no job had.
        "The app's small test programs": 20,
        'Check the shown Auto fit sequence cases': 30,
        'Prepare the onboarding test prerequisites': MACOS_TEST_LIMIT,
        "The app group's Python tests (tests/integration/app)": MACOS_APP_TIER_LIMIT,
        'Long app history case': 25,
        'Native scan, save and workflow tests': 35,
        "The app's Qt Quick Test tier": MACOS_APP_TIER_LIMIT,
    },
    'test-webassembly': {
        "Check the browser's kept data cache": 10,
        'Check the parallel engine in the browser': 20,
        'Check the browser fit routes and science': 50,
        'Check the one-worker browser fits and science': 30,
    },
}

# ADR-0147 budgets the seeded series separately on Linux and the weekly suite on macOS.
SYSTEM_JOB_MINUTES = {'system': LINUX_SYSTEM_MINUTES, 'system-macos': 120}

ASSISTANT_CONTROLS_BEFORE = (
    ''.join(
        f'pixi run -e app --skip-deps app-test-{name} || status=1\n'
        for name in (
            'trial-lock',
            'assistant-groups',
            'assistant-ui',
            'skill-targets',
            'assistant-lifetime',
            'load-attempts',
        )
    )
    + 'exit $status'
)
ASSISTANT_CONTROLS = (
    'programs=(edi_trial_lock_tests)\n'
    'commands=(\n'
    "'pixi run -e app --skip-deps app-test-trial-lock'\n"
    "'pixi run -e app --skip-deps app-test-assistant-groups'\n"
    "'pixi run -e app --skip-deps app-test-skill-targets'\n"
    "'pixi run -e app --skip-deps app-test-assistant-lifetime'\n"
    "'pixi run -e app --skip-deps app-test-combined-suites'\n"
    ')\n'
    'if [ "$APP_PLATFORM $CI_CADENCE" != \'macOS push\' ] && '
    '[ "$APP_PLATFORM $CI_CADENCE" != \'Linux night\' ]; then\n'
    'programs+=(edi_load_attempt_tests)\n'
    "commands+=('pixi run -e app --skip-deps app-test-load-attempts')\n"
    'fi\n'
    'programs+=(edi_online_search_tests)\n'
    "commands+=('pixi run -e app --skip-deps app-test-online-search')\n"
    'for program in "${programs[@]}"; do\n'
    'QT_QPA_PLATFORM=offscreen pixi run -e app --skip-deps python tools/ci/outcomes.py '
    'qt-list "build/app/app/$program" || status=1\n'
    'done\n'
    'bash tools/ci/run-each.sh "${commands[@]}" || status=1\n'
    'exit "$status"'
)

CHANGES = {
    # Every full run reads the list of known reds, the candidate too (ADR-0147).
    'changed settings': {'PYTEST_PLUGINS': KNOWN_REDS},
    'job settings': {'system': {'JOB_MINUTES': str(LINUX_SYSTEM_MINUTES)}},
    # The only settings a step may have gained, each with its values.
    'added settings': {
        'CRYSTA_SOURCE': {''},  # ADR-0148: where crysta comes from; empty is edi's own build
        'EDI_OUTCOMES': {'/fixture/edi/build/outcomes'},  # OUTCOMES
        'EDI_OUTCOME_PLATFORM': {'WebAssembly'},  # OUTCOMES
        'EDI_OUTCOME_PART': {
            'browser site',
            'browser survey',
            'assistant controls 4/110',
        },  # OUTCOMES
        'PYTEST_ADDOPTS': {'-p tools.ci.outcomes'},  # OUTCOMES
        'JOB_MINUTES': {'30', '40', '60', '90'},  # OUTCOMES: tests stop five minutes earlier
        'EDI_STATIC_APP_TREE': {'build/app'},  # the build job makes the moc sources (ROUTES)
        'APP_INPUTS_ATTEMPT': {'2'},  # the onboarding capture is made once a run (ROUTES)
        'EDI_APP_GROUP': {''},  # names a group on macOS only (ROUTES)
        'SYSTEM_PARTS': {'44'},  # ROUTES
        # ROUTES: git ends a fetch slower than this, and the checkout tries again.
        'GIT_HTTP_LOW_SPEED_LIMIT': {'500000'},
        'GIT_HTTP_LOW_SPEED_TIME': {'60'},
        # b96203f35: lists the tests that still read a shipped example, for a while.
        'EDI_LIVE_EXAMPLE_READS': {'report'},
        'SYSTEM_TIER': {'system'},  # ROUTES: the same job runs the CIF matrices
    },
    'steps': {
        # ROUTES: a job of its own builds the native code; the app job no longer waits for it.
        (
            'build-linux',
            NATIVE_BUILD,
        ): {
            'job': 'native-linux',
            'without': ['APP_PLATFORM'],
        },
        ('build-linux', 'Pack the validated native build'): {
            'job': 'native-linux',
            'without': ['APP_PLATFORM'],
        },
        # ROUTES: only the fast route leaves QML to be compiled when it loads.
        ('build-linux', APP_BUILD): {
            'command': [
                (
                    "EDI_APP_TARGETS='edi_app edi_app_tests edi_assistant_ui_tests'",
                    # 57d193d9f: the scan-save program is listed and run like the others.
                    (
                        'EDI_QML_CACHEGEN=OFF '
                        "EDI_APP_TARGETS='edi_app edi_app_tests edi_assistant_ui_tests "
                        "edi_scan_save_tests'"
                    ),
                )
            ],
            'if': [(" && steps.build.outcome == 'success'", '')],
        },
        # OUTCOMES: the notebooks keep their results and name every test over a second.
        ('notebooks', 'Execute the verification notebooks'): {
            'settings': {
                'EDI_OUTCOMES': '/fixture/edi/build/outcomes',
                'EDI_OUTCOME_PART': 'notebooks',
                'PYTEST_ADDOPTS': '-p tools.ci.outcomes --durations=0 --durations-min=1',
            },
        },
        # ROUTES: the static checks run on Linux only.
        ('build-linux', 'List the files the static checks take from this build'): {
            'if': [
                (
                    "runner.os != 'Windows'",
                    (
                        "(runner.os != 'macOS' || needs.changes.outputs.static_macos != '0') && "
                        "runner.os != 'Windows'"
                    ),
                )
            ],
        },
        # "The build job of each desktop platform also hands on the moc sources" (ADR-0147).
        ('moc-linux', "Generate the platform's moc files"): {
            'job': 'build-linux',
            'command': [
                (
                    'pixi run -e app --skip-deps app-moc',
                    (
                        'pixi run -e app --skip-deps app-moc\n'
                        'python3 tools/ci/moc_artifact.py pack "$EDI_STATIC_APP_TREE" '
                        'build/moc-artifact\n'
                        'echo "artifact=edi-moc-$APP_PLATFORM-$GITHUB_RUN_ATTEMPT" >> '
                        '"$GITHUB_OUTPUT"'
                    ),
                )
            ],
            'if': [
                (
                    "steps.inputs.outputs.run == 'true'",
                    (
                        "${{ needs.changes.outputs.mode == 'full' && !cancelled() && "
                        "steps.static-list.outcome == 'success' }}"
                    ),
                )
            ],
        },
        # That build job has its own configured tree.
        ('moc-linux', "Configure the app's build tree"): {'dropped': True},
        # ROUTES: the CIF matrices have a job of their own, without the series.
        # edi 0e45d7b45: the system part that runs the seeded series gets its full budget.
        ('system', 'Build the native code'): {'settings': {'JOB_MINUTES': '115'}},
        ('system', 'Verify the restored app executable set'): {'settings': {'JOB_MINUTES': '115'}},
        ('system', 'Seeded series (slow cadence)'): {
            'settings': {'JOB_MINUTES': '115'},
            'command': [
                (
                    'pixi run slow-seeded-series',
                    'if [ "$SYSTEM_TIER" = system ]; then pixi run slow-seeded-series; fi',
                )
            ],
            'if': [('matrix.part == 1', "matrix.part == 1 && env.SYSTEM_TIER != 'cif'")],
        },
        # "The assistant's interface tests are a step of their own" (ADR-0147); see OWN_STEPS.
        ('test-linux', 'Check assistant edits, controls and runtime lifetime'): {
            'command': [
                # af6052d0e and 57d193d9f: each program names its cases before the first one runs,
                # every command runs, and one failure stays red. The night has the load attempts
                # in parts of their own (assistant_load_night).
                (ASSISTANT_CONTROLS_BEFORE, ASSISTANT_CONTROLS),
            ],
        },
        # PR #790: the two-thread witness outgrew the test shard; see OWN_STEPS.
        ('test-linux', TWO_THREADS): {'dropped': True},
        ('test-linux', 'Fetch the tiny speech model for the voice input tests'): {
            'if': [
                (
                    "steps.shard.outputs.assistant == 'true'",
                    (
                        "steps.shard.outputs.assistant == 'true' || "
                        "steps.shard.outputs.assistant_ui == 'true' || "
                        "steps.shard.outputs.assistant_ui_long == 'true' || "
                        "steps.shard.outputs.assistant_ui_slow == 'true'"
                    ),
                )
            ],
        },
        # ADR-0147: both tests report even when audio capture fails first.
        ('test-linux', 'Voice input recogniser, request owner and Unicode install path'): {
            'command': [
                (
                    (
                        'pixi run -e app --skip-deps app-test-audio-capture\n'
                        'pixi run -e app --skip-deps app-test-voice'
                    ),
                    (
                        'status=0\n'
                        'pixi run -e app --skip-deps app-test-audio-capture || status=1\n'
                        'pixi run -e app --skip-deps app-test-voice || status=1\n'
                        'exit $status'
                    ),
                )
            ],
        },
        # ADR-0121: the walkthrough and built-in lesson replays run in separate parts.
        ('test-linux', 'Fast replay of the documentation walkthroughs'): {
            'command': [
                (
                    'pixi run -e app --skip-deps docs-replay',
                    (
                        'pixi run -e app --skip-deps python tools/docs/replay_plans.py '
                        'build/docs-replay --walkthroughs-only'
                    ),
                ),
            ],
        },
        # ROUTES: app_tiers names the parts at night too; a pull request leaves the step out.
        ('test-linux', "The app's Qt Quick Test tier"): {
            'if': [
                (
                    "steps.shard.outputs.app_nightly == 'true'",
                    "steps.shard.outputs.app_tiers == 'true' && env.CI_CADENCE != 'pr'",
                )
            ],
        },
        # OUTCOMES: "pytest, the C++ programs, the Qt Quick files, the lessons and the browser
        # checks all write the same form".
        ('test-webassembly', 'Check the parallel engine in the browser'): recorded(
            'parallel-timing',
            BROWSER + ' --ci-timing-only "$RUNNER_TEMP/edi-webapp-checks/parallel"',
        ),
        ('test-webassembly', 'Check the browser fit routes and science'): recorded(
            'parallel-fits',
            BROWSER + ' --ci-functional-only "$RUNNER_TEMP/edi-webapp-checks/parallel"',
        ),
        ('test-webassembly', 'Check the one-worker browser fits and science'): recorded(
            'one-worker-fits',
            BROWSER + ' --ci-one-worker-only "$RUNNER_TEMP/edi-webapp-checks/parallel"',
        ),
        ('test-webassembly', "Check the browser's kept data cache"): recorded(
            'data-cache', 'pixi run --skip-deps bash tools/ci/web-data-cache-check.sh'
        ),
        ('test-webassembly', 'Check the first click after opening a project'): recorded(
            'first-click',
            'pixi run --skip-deps wasm-check "$RUNNER_TEMP/edi-webapp-checks/first-click" '
            'tests/system/manual/e04_t11_browser.mjs --project-open-click-only',
        ),
        ('test-webassembly', 'Survey event windows in the browser'): {
            'command': [('-m pytest ', '-m pytest -p tools.ci.outcomes ')],
        },
        # crysta's own checks moved to its workflow (ADR-0147 and ADR-0148); see OWN_STEPS.
        ('test-webassembly', 'Check the parallel worker observers'): {'dropped': True},
        ('test-webassembly', 'Check the scalar and SIMD observers'): {'dropped': True},
    },
}

# Reviewed additions that are required on the accepted Linux routes.
REQUIRED_TASK_CHANGES = {'app-test-assistant-lifetime', 'app-test-scan-save'}

# Tasks the accepted steps call. Each change names the reviewed command it replaces.
TASKS = {
    # 566c627b1: the same program runs, and a listed test without a result is a failure.
    'app-test-trial-lock': [
        (
            'QT_QPA_PLATFORM=offscreen build/app/app/edi_trial_lock_tests',
            (
                'QT_QPA_PLATFORM=offscreen python tools/ci/outcomes.py qt-run '
                'build/app/app/edi_trial_lock_tests'
            ),
        ),
    ],
    'app-test-load-attempts': [
        (
            'QT_QPA_PLATFORM=offscreen build/app/app/edi_load_attempt_tests',
            (
                'QT_QPA_PLATFORM=offscreen python tools/ci/outcomes.py qt-run '
                'build/app/app/edi_load_attempt_tests'
            ),
        ),
    ],
    # 81044912a: run the same binary and recognize only the registered native assertion.
    'app-test-scan-save': [
        (
            (
                'QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software '
                'build/app/app/edi_scan_save_tests'
            ),
            (
                'QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software '
                'python tools/ci/scan_save_outcomes.py build/app/app/edi_scan_save_tests'
            ),
        ),
    ],
    'app-test-assistant-lifetime': [
        (
            'tests/fixtures/assistant_fixes/check_process_lifetime.py --noconftest',
            (
                'tests/fixtures/assistant_fixes/check_process_lifetime.py '
                'tests/fixtures/app_start/check_garbage_collection.py --noconftest'
            ),
        ),
    ],
    # ADR-0147: the native UI and provider checks run independently and either failure stays red.
    'app-test-assistant-ui': [
        (
            (
                'bash tools/ci/app-test-target.sh edi_assistant_ui_tests '
                'app/edi_assistant_ui_tests && '
                'QT_QPA_PLATFORM=offscreen build/app/app/edi_assistant_ui_tests && '
                'python -m pytest tests/integration/app/test_provider_runtime.py '
                'tests/system/app/test_claude_account_journey.py --noconftest -o addopts= -q'
            ),
            (
                'bash tools/ci/run-each.sh '
                "'bash tools/ci/app-test-target.sh edi_assistant_ui_tests "
                'app/edi_assistant_ui_tests && '
                "bash tools/ci/app-test-assistant-ui.sh build/app/app/edi_assistant_ui_tests' "
                "'python -m pytest tests/integration/app/test_provider_runtime.py "
                "tests/system/app/test_claude_account_journey.py --noconftest -o addopts= -q'"
            ),
        ),
    ],
    'cli-projects': [
        (
            'python tools/checks/example_catalogue.py --check && ',
            (
                'python tools/checks/example_catalogue.py --check && '
                'python tools/checks/collection_names.py && '
            ),
        ),
        (
            'python tools/dev/example_metadata.py --check',
            (
                'python tools/docs/python-reference.py --check && '
                'python tools/dev/example_metadata.py --check'
            ),
        ),
        (' --noconftest', ' tools/docs/test_python_reference.py --noconftest'),
    ],
    # The observed app also opens plain tables of data, so its host is built beside it.
    'tutorial-transactions': [
        (
            'python tools/ci/tutorial_transaction_inputs.py pack',
            (
                'python -m tests.fixtures.plain_data.host --native build/app '
                '--output build/tutorial-transactions/plain-data && '
                'python tools/ci/tutorial_transaction_inputs.py pack'
            ),
        )
    ],
}

# Work that left an accepted step and has its own step now: workflow, job, step and command.
OWN_STEPS = [
    ('ci.yml', 'two-threads-linux', TWO_THREADS, 'pixi run --skip-deps tsan-worker'),
    (
        'ci.yml',
        'test-linux',
        'Check the slow shown Auto fit cases',
        (
            'pixi run -e app --skip-deps bash tools/ci/app-test-assistant-ui.sh '
            'build/app/app/edi_assistant_ui_tests'
        ),
    ),
    (
        'ci.yml',
        'test-linux',
        'Fast replay of the built-in App lessons',
        (
            'pixi run -e app --skip-deps python tools/docs/replay_plans.py '
            'build/docs-replay --lesson-results-only --part "$LESSONS_PART"'
        ),
    ),
    (
        'ci.yml',
        'test-linux',
        "Check the assistant's interface",
        (
            '# The first part also runs the Python tests of that task.\n'
            'case "$EDI_ASSISTANT_UI_PART" in\n'
            '  1/*) pixi run -e app --skip-deps app-test-assistant-ui ;;\n'
            '  *) pixi run -e app --skip-deps bash tools/ci/app-test-assistant-ui.sh '
            'build/app/app/edi_assistant_ui_tests ;;\n'
            'esac\n'
        ),
    ),
    (
        'crysta.yml',
        'browser-observers',
        'Check the parallel worker observers',
        'pixi run -e app --skip-deps crysta-browser-observers threads "$RUNNER_TEMP/observers"',
    ),
    (
        'crysta.yml',
        'browser-observers',
        'Check the scalar and SIMD observers',
        'pixi run -e app --skip-deps crysta-browser-observers simd "$RUNNER_TEMP/observers"',
    ),
]

# ADR-0147, the fast route: "Linux build, lint and the selected tests". These accepted steps
# stay on a pull request and on a push to dev; the other full steps wait for the night.
FAST_JOBS = {'changes', 'lint'}
FAST_BUILD_STEPS = {
    NATIVE_BUILD,
    'Pack the validated native build',
    "Zero the compiler cache's statistics",
    APP_BUILD,
}
