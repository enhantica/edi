// SPDX-License-Identifier: BSD-3-Clause
import EasyApplication.Gui.Elements as EaElements

// Why a field's value is refused or outside its range: the base's tooltip, as every other tooltip in the app, with
// its border in the red of the warned text and its background tinted by it (the owner's note 6). It explains a red
// value, so it follows the tooltip level as an important one: shown at All and Important, not at Off.
EaElements.ToolTip {
    warning: true
}
