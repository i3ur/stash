import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The selected remote: whether it can be reached, what the last runs did,
// the actions, and what rclone is doing right now.
Item {
    id: panel
    property bool archivesVisible: false
    signal backUpRequested()
    signal archivesToggled()

    Material.roundedScale: theme.radius

    readonly property var storage: backend.state.connect ? backend.state.connect.storage : undefined
    readonly property var lastBackup: backend.state.backup
    readonly property var lastDryRun: backend.state.dryrun
    readonly property var lastCheck: backend.state.check
    readonly property string home: backend.root.replace(/\/Backups$/, "")

    function tilde(path) { return path ? path.replace(home, "~") : "" }
    function count(n) { return Number(n || 0).toLocaleString(Qt.locale(), 'f', 0) }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 16
        visible: backend.current >= 0

        // Header
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 10000
                spacing: 2
                Label {
                    text: (backend.remote.name || "").replace(/:$/, "")
                    font.pixelSize: 26
                    font.weight: Font.DemiBold
                }
                Label {
                    opacity: 0.6
                    text: panel.storage
                          ? qsTr("%1 used of %2 · %3 in trash")
                                .arg(backend.formatBytes(panel.storage.used))
                                .arg(backend.formatBytes(panel.storage.total))
                                .arg(backend.formatBytes(panel.storage.trashed || 0))
                          : backend.running && backend.runningKind === "connect" ? qsTr("Connecting…")
                          : qsTr("Not connected")
                }
            }
            Button {
                text: qsTr("Open mirror")
                flat: true
                enabled: backend.mirrorExists
                onClicked: backend.openPath(backend.remote.mirror)
                ToolTip.visible: hovered
                ToolTip.text: tilde(backend.remote.mirror) + "  (O)"
            }
        }

        // What's wrong, in words, with the one thing that fixes it.
        Banner {
            Layout.fillWidth: true
            visible: backend.problem !== "" && !backend.running
            critical: backend.problem !== "cancelled" && backend.problem !== "busy"
            text: backend.problemMessage
            actionText: backend.problem === "reconnect" ? qsTr("Reconnect (R)")
                      : backend.problem === "differences" ? qsTr("Back up (Space)")
                      : backend.problem === "offline" ? qsTr("Try again (T)") : ""
            onAction: backend.problem === "reconnect" ? backend.reconnect()
                    : backend.problem === "differences" ? panel.backUpRequested()
                    : backend.run("connect")
        }
        Repeater {
            model: backend.warnings
            delegate: Banner {
                required property string modelData
                Layout.fillWidth: true
                visible: !backend.running
                critical: false
                text: modelData === "sharedClient"
                      ? qsTr("%1 uses rclone's shared Google client, which stops working during 2026. Set up your own client ID: https://rclone.org/drive/#making-your-own-client-id").arg(backend.remote.name)
                      : qsTr("Some folders on Drive hold two files with the same name; only one of each was copied. Run: rclone dedupe list %1").arg(backend.remote.name)
            }
        }

        // Last results
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            StatCard {
                Layout.fillWidth: true
                title: qsTr("Last backup")
                value: panel.lastBackup ? backend.ago(panel.lastBackup.finished, backend.now, translator.language) : qsTr("Never")
                good: panel.lastBackup ? panel.lastBackup.ok : undefined
                detail: panel.lastBackup
                        ? qsTr("%1 copied · %2 archived").arg(count(panel.lastBackup.copied)).arg(count(panel.lastBackup.archived))
                        : tilde(backend.remote.mirror)
            }
            StatCard {
                Layout.fillWidth: true
                title: qsTr("Last check")
                value: panel.lastCheck ? backend.ago(panel.lastCheck.finished, backend.now, translator.language) : qsTr("Never")
                good: panel.lastCheck ? panel.lastCheck.ok : undefined
                detail: panel.lastCheck && panel.lastCheck.differences >= 0
                        ? qsTr("%1 differences · %2 matching").arg(count(panel.lastCheck.differences)).arg(count(panel.lastCheck.matching))
                        : panel.lastCheck ? (panel.lastCheck.message || "") : qsTr("Compares Drive with the mirror")
            }
            StatCard {
                Layout.fillWidth: true
                title: qsTr("Last dry run")
                value: panel.lastDryRun ? backend.ago(panel.lastDryRun.finished, backend.now, translator.language) : qsTr("Never")
                good: panel.lastDryRun ? panel.lastDryRun.ok : undefined
                detail: panel.lastDryRun
                        ? qsTr("%1 to copy · %2 to archive").arg(count(panel.lastDryRun.copied)).arg(count(panel.lastDryRun.archived))
                        : qsTr("Shows what a backup would do")
            }
        }

        // Actions
        Flow {
            Layout.fillWidth: true
            spacing: 8
            visible: !backend.running
            Button {
                text: qsTr("Back up") + "  ␣"
                highlighted: true
                Material.foreground: theme.accentForeground
                onClicked: panel.backUpRequested()
            }
            Button { text: qsTr("Dry run") + "  D"; onClicked: backend.run("dryrun") }
            Button { text: qsTr("Check") + "  C"; enabled: backend.mirrorExists; onClicked: backend.run("check") }
            Button { text: qsTr("Test connection") + "  T"; flat: true; onClicked: backend.run("connect") }
            Button { text: qsTr("Reconnect") + "  R"; flat: true; onClicked: backend.reconnect() }
        }

        // Progress
        ColumnLayout {
            Layout.fillWidth: true
            visible: backend.running
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    font.weight: Font.Medium
                    text: {
                        const name = backend.runningRemote
                        switch (backend.runningKind) {
                        case "backup": return qsTr("Backing up %1 · %2 copied").arg(name).arg(count(backend.copied))
                        case "dryrun": return qsTr("Dry run of %1 · %2 to copy").arg(name).arg(count(backend.copied))
                        case "check": return qsTr("Checking %1 against the mirror…").arg(name)
                        case "export": return qsTr("Exporting to %1 · %2 copied").arg(name).arg(count(backend.copied))
                        case "verify": return qsTr("Comparing the copy on %1 with the backups…").arg(name)
                        default: return qsTr("Connecting to %1…").arg(name)
                        }
                    }
                }
                Label {
                    visible: backend.progress >= 0
                    text: Math.round(backend.progress * 100).toLocaleString(Qt.locale(), 'f', 0) + " %"
                    opacity: 0.7
                }
                Button { text: qsTr("Cancel") + "  Esc"; flat: true; onClicked: backend.cancel() }
            }
            ProgressBar {
                Layout.fillWidth: true
                indeterminate: backend.progress < 0
                value: Math.max(0, backend.progress)
            }
            Label {
                Layout.fillWidth: true
                text: backend.currentFile
                opacity: 0.5
                font.pixelSize: 12
                elide: Text.ElideMiddle
            }
        }

        // Activity log or archives
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            TabBar {
                id: tabs
                currentIndex: panel.archivesVisible ? 1 : 0
                onCurrentIndexChanged: if ((currentIndex === 1) !== panel.archivesVisible) panel.archivesToggled()
                background: null
                TabButton { text: qsTr("Activity"); width: implicitWidth }
                TabButton {
                    text: qsTr("Archives (%1)").arg(backend.archives.length) + "  A"
                    width: implicitWidth
                }
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Full log") + "  L"
                flat: true
                onClicked: backend.openPath(backend.remote.log)
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: "#141417"
            radius: theme.radius

            ListView {
                id: logView
                anchors.fill: parent
                anchors.margins: 12
                visible: !panel.archivesVisible
                clip: true
                model: backend.log
                // Once the list is capped its count no longer changes, so follow
                // every new model and lay it out before jumping to the end.
                onModelChanged: Qt.callLater(() => { forceLayout(); positionViewAtEnd() })
                delegate: Label {
                    required property string modelData
                    width: ListView.view.width
                    text: modelData
                    font.family: "monospace"
                    font.pixelSize: 12
                    opacity: 0.8
                    elide: Text.ElideMiddle
                }
                ScrollBar.vertical: ScrollBar {}
            }
            Label {
                anchors.centerIn: parent
                visible: !panel.archivesVisible && logView.count === 0
                opacity: 0.4
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Nothing has run yet.\nSpace backs up, D shows what a backup would do.")
            }

            ListView {
                id: archiveView
                anchors.fill: parent
                anchors.margins: 8
                visible: panel.archivesVisible
                clip: true
                spacing: 2
                model: backend.archives
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    onClicked: backend.openPath(modelData.path)
                    contentItem: RowLayout {
                        Label { Layout.fillWidth: true; text: modelData.name; font.family: "monospace" }
                        Label { text: qsTr("%n files", "", modelData.files); opacity: 0.6 }
                        Label { text: backend.formatBytes(modelData.bytes); opacity: 0.6; Layout.preferredWidth: 90; horizontalAlignment: Text.AlignRight }
                    }
                }
                ScrollBar.vertical: ScrollBar {}
            }
            Label {
                anchors.centerIn: parent
                width: parent.width - 48
                wrapMode: Text.Wrap
                visible: panel.archivesVisible && archiveView.count === 0
                opacity: 0.4
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("No archives yet. When a backup finds files changed or deleted on Drive, the old copies are kept here instead of being thrown away.")
            }
        }
    }

    Label {
        anchors.centerIn: parent
        width: parent.width - 96
        visible: backend.current < 0
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        opacity: 0.7
        text: backend.problemMessage || qsTr("Looking for rclone remotes…")
    }
}
