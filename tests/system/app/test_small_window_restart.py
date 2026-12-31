"""A user's last narrow pane survives exit and a fresh application process."""

from tests.system.app.test_release_application_behavior import run_release_case


def test_small_window_remembers_the_last_choice_after_restart(tmp_path, monkeypatch):
    settings = tmp_path / 'settings'
    settings.mkdir()
    monkeypatch.setenv('EDI_TEST_SETTINGS_DIR', str(settings))
    for observation in (
        'test_first_start_selects_main_then_changes_to_sidebar',
        'test_restart_reads_the_last_selected_sidebar',
    ):
        run_release_case(tmp_path, 'small_window_restart', 'SmallWindowRestart', observation)
