import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A problem or warning in words, with the one action that fixes it.
Rectangle {
    id: banner
    property bool critical: true
    property alias text: message.text
    property string actionText: ""
    signal action()

    Material.roundedScale: theme.radius

    implicitHeight: row.implicitHeight + 20
    radius: theme.radius
    color: critical ? Qt.rgba(0.94, 0.33, 0.31, 0.14) : Qt.rgba(1, 1, 1, 0.05)
    border.width: 1
    border.color: critical ? "#ef5350" : Qt.rgba(1, 1, 1, 0.15)

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 8
        spacing: 12
        Label {
            id: message
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }
        Button {
            visible: banner.actionText !== ""
            text: banner.actionText
            highlighted: true
            Material.foreground: theme.accentForeground
            onClicked: banner.action()
        }
    }
}
