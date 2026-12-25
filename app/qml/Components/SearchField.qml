// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Elements as EaElements

// A field that searches or filters a list: its hint and what is typed stand at the left, as text does; the base's
// field holds a number, at the right.
EaElements.TextField {
    horizontalAlignment: TextInput.AlignLeft
}
