#!/usr/bin/env bash
# The CI lint job's checks (.github/workflows/ci.yml), so a local run and CI agree. Every check runs and
# reports even when an earlier one fails; the exit status is 1 if any failed.
# Usage: lint.sh [style|policy]   (no argument: both, as `pixi run lint` and the pre-push hook run them)
set -u
style=(check format-check entity-path-check)
policy=(weakref-policy tutorial-exclusions tutorial-code notebook-outputs wheel-packages report-pattern-panes
        generated-regions motif-sync-test category-census-check parameter-links-check docs-links-check docs-links-test corpus-copy-test issue-forms no-isodistort-check skill-ui-ids linked-data-owner-check
        table-widths-check category-tiers-check structure-controls-check)
case "${1:-all}" in
    style) tasks=("${style[@]}") ;;
    policy) tasks=("${policy[@]}") ;;
    all) tasks=("${style[@]}" "${policy[@]}") ;;
    *) echo "usage: lint.sh [style|policy]" >&2; exit 2 ;;
esac
status=0
failed=()
# What CI may store and print of crysta's source, read from the workflows with any Python that has PyYAML.
if [ "${1:-all}" != style ]; then
    if ! python3 tools/ci/portable_paths.py; then
        status=1
        failed+=(portable-paths)
    fi
    # A button in a table row draws no box, only its icon or text.
    if ! python3 tools/checks/row_buttons.py; then
        status=1
        failed+=(row-buttons)
    fi
    # Double numbers, sizes and status lines of the ADRs. It only reports; with --gate it fails on a new one.
    if ! python3 tools/checks/adrs.py --self-test || ! python3 tools/checks/adrs.py; then
        status=1
        failed+=(adrs)
    fi
    # Measured data and instrument files load through one menu, its file types from the core.
    if ! python3 tools/checks/load_menus.py; then
        status=1
        failed+=(load-menus)
    fi
    # One drawing of the radio button, the base's.
    if ! python3 tools/checks/radio_buttons.py --self-test || ! python3 tools/checks/radio_buttons.py; then
        status=1
        failed+=(radio-buttons)
    fi
    # The web app calls no function of the sources it leaves out, which else only its linker finds (ADR-0023).
    if ! python3 tools/checks/web_calls.py --self-test || ! python3 tools/checks/web_calls.py; then
        status=1
        failed+=(web-calls)
    fi
    # A name declared under an #if for one system is used only there; the other systems' builds stop on it (ADR-0153).
    if ! python3 tools/checks/one_platform.py --self-test || ! python3 tools/checks/one_platform.py; then
        status=1
        failed+=(one-platform)
    fi
    # Whose outcome and numbers a saved fit holds is answered in one place (ADR-0154).
    if ! python3 tools/checks/fit_readers.py --self-test || ! python3 tools/checks/fit_readers.py; then
        status=1
        failed+=(fit-readers)
    fi
    # Text takes its colour from the text roles of EaStyle.Colors (ADR-0140).
    if ! python3 tools/checks/text_colours.py --self-test || ! python3 tools/checks/text_colours.py; then
        status=1
        failed+=(text-colours)
    fi
    # The next release's notes stay short, as the app shows them in its update window (ADR-0072).
    if ! python3 tools/checks/release_notes.py --self-test || ! python3 tools/checks/release_notes.py --gate; then
        status=1
        failed+=(release-notes)
    fi
    if ! python3 tests/fixtures/gui_contract_report/check_reducer.py; then
        status=1
        failed+=(gui-contract-reducer)
    fi
    # Every test file and native test program has a CI job, or stands in a dated list.
    if ! pixi run --skip-deps python tools/checks/tests_have_a_job.py --self-test ||
        ! pixi run --skip-deps python tools/checks/tests_have_a_job.py; then
        status=1
        failed+=(tests-have-a-job)
    fi
    with=(python3)
    python3 -c 'import yaml' 2>/dev/null || with=(pixi run python)
    if ! "${with[@]}" tools/ci/source_publishers.py; then
        status=1
        failed+=(source-publishers)
    fi
    # Every platform's jobs follow one shape (ADR-0121).
    if ! "${with[@]}" tools/ci/ci_shape.py; then
        status=1
        failed+=(ci-shape)
    fi
    if ! PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 pixi run --skip-deps python -m pytest --noconftest \
        -o addopts= tests/fixtures/ci/check_cadence.py tests/fixtures/ci/check_workflow_conditions.py \
        tests/fixtures/ci/check_required_steps.py tests/fixtures/ci/check_outcomes.py tests/fixtures/ci/check_system_split.py \
        tests/fixtures/ci/check_caches.py \
        tests/fixtures/ci/check_job_rules.py tests/fixtures/ci/check_portable_compile.py \
        tests/fixtures/ci/check_cpp_portability.py tests/fixtures/ci/check_signing_retry.py \
        tests/fixtures/ci/check_lesson_cli.py tests/fixtures/ci/check_dev_webapp.py \
        tests/fixtures/ci/check_crysta_archives.py tests/fixtures/ci/check_static_inputs.py \
        tests/fixtures/lesson_release/check_provenance.py tests/fixtures/native_reuse/check_reuse.py -q; then
        status=1
        failed+=(ci-cadence)
    fi
    if ! "${with[@]}" tools/docs/app_builtin_tutorials.py --check; then
        status=1
        failed+=(built-in-tutorials)
    fi
    if ! "${with[@]}" tools/docs/card_targets.py --check; then
        status=1
        failed+=(card-targets)
    fi
    if ! "${with[@]}" tools/docs/lesson_estimates.py --check; then
        status=1
        failed+=(lesson-timing)
    fi
    # Every workflow signs in to the one GitHub App with the repository secret CRYSTA_READ_KEY and asks for a
    # token of the one repository and right it needs. No branch may bring back another name for that key, nor
    # the old environment, nor spell the source repository's address (ADR-0148).
    if grep -rnE 'ENHANTICA_APP_KEY|CRYSTA_SOURCE_KEY|EDI_APP_KEY|environment: crysta-sdk|crysta-sdk'"'"' \}\}' .github \
        || grep -rnE 'enhantica/crysta\b|repositories: crysta$' .github tools/ci --exclude=lint.sh; then
        echo "lint: sign in with CRYSTA_READ_KEY and read crysta by vars.CRYSTA_SOURCE in the environment crysta-source (ADR-0148)" >&2
        status=1
        failed+=(app-key-name)
    fi
    # C++ that GCC, Clang and MSVC all accept, its constants from std::numbers (ADR-0153).
    if ! python3 tools/checks/cpp_portability.py; then
        status=1
        failed+=(cpp-portability)
    fi
fi
# edi's icon copies against motif's build at the pinned commit (ADR-0127). A fork's pull request cannot read
# motif, so CI sets MOTIF_OFFLINE there and only the pin's hashes are compared.
if [ "${1:-all}" != style ]; then
    if [ -n "${MOTIF_OFFLINE:-}" ]; then motif=(--offline); else motif=(); fi
    if ! pixi run motif-check "${motif[@]}"; then
        status=1
        failed+=(motif-check)
    fi
    if ! pixi run --locked -e font-tools check-fallback-fonts; then
        status=1
        failed+=(check-fallback-fonts)
    fi
    # The web app carries every built-in font in its main file.
    if ! python3 tools/ci/web_size.py; then
        status=1
        failed+=(web-size)
    fi
fi
for task in "${tasks[@]}"; do
    if ! pixi run "$task"; then
        status=1
        failed+=("$task")
    fi
done
if ((status)); then
    echo "lint: failed: ${failed[*]}" >&2
fi
exit $status
