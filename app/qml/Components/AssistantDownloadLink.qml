// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import edi.app

IconLink {
    objectName: "assistant.desktopOnly.download"
    fontIcon: "ed:external-link"
    text: qsTr("Open the desktop download page")
    onClicked: Qt.openUrlExternally("https://easydiffraction.org/application/desktop/")
}
