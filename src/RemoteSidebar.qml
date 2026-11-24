import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The rclone remotes, one per Google account (or other cloud), with when each
// was last backed up.
Rectangle {
    id: sidebar
    color: "#141417"

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        Label {
            text: "Stash"
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Backups in %1").arg(backend.root.replace(/^\/home\/[^\/]+/, "~"))
            opacity: 0.55
            elide: Text.ElideMiddle
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 8
            clip: true
            spacing: 4
            model: backend.remotes
            currentIndex: backend.current

            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool selected: index === backend.current
                readonly property bool busy: backend.running && backend.runningRemote === modelData.name

                width: ListView.view.width
                height: 62
                radius: theme.radius
                color: selected ? Qt.rgba(1, 1, 1, 0.08) : hover.hovered ? Qt.rgba(1, 1, 1, 0.04) : "transparent"
                border.width: selected ? 1 : 0
                border.color: theme.accent

                HoverHandler { id: hover }
                TapHandler { onTapped: backend.select(row.index) }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10

                    // Green when the login worked last time, red when it
                    // didn't, grey before the first test.
                    Rectangle {
                        width: 10; height: 10; radius: 5
                        color: row.busy ? theme.accent
                             : row.modelData.connected === true ? "#4caf50"
                             : row.modelData.connected === false ? "#ef5350" : "#666"
                        SequentialAnimation on opacity {
                            running: row.busy
                            loops: Animation.Infinite
                            NumberAnimation { to: 0.3; duration: 600 }
                            NumberAnimation { to: 1; duration: 600 }
                            onStopped: parent.opacity = 1
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name.replace(/:$/, "")
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            opacity: 0.6
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            text: row.busy ? qsTr("Working…")
                                : row.modelData.lastBackup
                                  ? (row.modelData.lastBackupOk ? qsTr("Backed up %1") : qsTr("Backup failed %1"))
                                        .arg(backend.ago(row.modelData.lastBackup, backend.now, translator.language))
                                  : qsTr("Never backed up")
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("? for shortcuts")
            opacity: 0.4
            font.pixelSize: 12
        }
    }
}
