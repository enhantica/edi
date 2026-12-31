// SPDX-License-Identifier: BSD-3-Clause
import QtTest
import "../../unit/app"

SmallWindowSession {
    name: "SmallWindowRestart"

    function test_first_start_selects_main_then_changes_to_sidebar() {
        start();
        panes(true, false);
        buttons("main");
        press(sidebarButton);
        panes(false, true);
    }

    function test_restart_reads_the_last_selected_sidebar() {
        start();
        panes(false, true);
        buttons("sidebar");
    }

}
