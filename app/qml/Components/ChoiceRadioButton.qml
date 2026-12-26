// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Elements as EaElements

import edi.app

// A dialog's choice (Open project and Save project as: Folder or Zip archive): its text wraps, and the rows sit closer
// than usual, as one group. Disabled, it is grey as a whole with no hover or press feedback, as every radio button.
EaElements.RadioButton {
    verticalPadding: AppSizes.choiceRowPadding
    wrapMode: Text.Wrap
}
