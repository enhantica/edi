// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Run with QT_QPA_PLATFORM=offscreen:configfile=<path to screens.json>.
TestCase {
    name: "WindowGeometry"

    function initTestCase() {
        compare(Qt.application.screens.length, 2);
    }

    function test_positions_on_a_screen_are_kept() {
        compare(ApplicationInfo.onScreenPosition(50, 50, 800, 600), Qt.point(50, 50));
        compare(ApplicationInfo.onScreenPosition(1300, 400, 800, 600), Qt.point(1300, 400));
    }

    function test_positions_off_screen_return_to_primary() {
        compare(ApplicationInfo.onScreenPosition(-2000, -2000, 800, 600), Qt.point(200, 100));
    }

    function test_positions_in_a_gap_return_to_primary() {
        compare(ApplicationInfo.onScreenPosition(1300, 100, 800, 600), Qt.point(200, 100));
    }
}
