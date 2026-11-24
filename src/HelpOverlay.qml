import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Every shortcut, on ?.
Rectangle {
    id: overlay
    signal dismissed()
    color: Qt.rgba(0, 0, 0, 0.78)

    TapHandler { onTapped: overlay.dismissed() }

    readonly property var shortcuts: [
        ["Space", qsTr("Back up the selected remote")],
        ["D", qsTr("Dry run: show what a backup would do")],
        ["C", qsTr("Check the mirror against Drive")],
        ["T", qsTr("Test the connection")],
        ["R", qsTr("Reconnect (sign in again)")],
        ["Esc", qsTr("Cancel the running job")],
        ["O", qsTr("Open the mirror folder")],
        ["L", qsTr("Open the full log")],
        ["A", qsTr("Show archives / activity")],
        ["E", qsTr("Export everything to the plugged-in disk")],
        ["↑ ↓  K J", qsTr("Previous / next remote")],
        ["F5", qsTr("Reload remotes")],
        ["?", qsTr("Show / hide shortcuts")],
        ["Q", qsTr("Quit")]
    ]

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, grid.implicitWidth + 64)
        height: grid.implicitHeight + 64
        color: "#18181b"
        radius: theme.radius
        border.color: theme.accent
        border.width: 1

        GridLayout {
            id: grid
            anchors.centerIn: parent
            columns: 2
            columnSpacing: 24
            rowSpacing: 10
            Repeater {
                model: overlay.shortcuts.length * 2
                delegate: Label {
                    required property int index
                    readonly property var entry: overlay.shortcuts[Math.floor(index / 2)]
                    text: index % 2 === 0 ? entry[0] : entry[1]
                    color: index % 2 === 0 ? theme.accent : "white"
                    font.family: index % 2 === 0 ? "monospace" : Qt.application.font.family
                    font.weight: index % 2 === 0 ? Font.DemiBold : Font.Normal
                    Layout.alignment: index % 2 === 0 ? Qt.AlignRight : Qt.AlignLeft
                }
            }
        }
    }
}
