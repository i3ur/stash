import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1040
    height: 700
    minimumWidth: 760
    minimumHeight: 500
    visible: true
    title: "Stash"
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool archivesVisible: false

    // A first backup of a big Drive is worth previewing, as the user's own
    // notes suggest; afterwards Space just backs up.
    function backUp() {
        if (backend.running || backend.current < 0)
            return
        if (!backend.mirrorExists && !backend.state.dryrun)
            firstRun.open()
        else
            backend.run("backup")
    }

    function quit() {
        if (backend.running)
            quitConfirm.open()
        else
            Qt.quit()
    }

    onClosing: close => {
        if (backend.running) {
            close.accepted = false
            quitConfirm.open()
        }
    }

    readonly property bool dialogOpen: firstRun.visible || quitConfirm.visible

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.quit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.backUp() }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.run("dryrun") }
    Shortcut { sequence: "C"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.run("check") }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.run("connect") }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.reconnect() }
    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.openPath(backend.remote.mirror) }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.openPath(backend.remote.log) }
    Shortcut { sequence: "A"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: win.archivesVisible = !win.archivesVisible }
    Shortcut { sequence: "F5"; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen && !backend.running; onActivated: backend.refresh() }
    Shortcut {
        sequences: ["Escape"]
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible) win.helpVisible = false
            else if (backend.running) backend.cancel()
        }
    }
    Shortcut { sequences: ["Up", "K"]; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.select(Math.max(0, backend.current - 1)) }
    Shortcut { sequences: ["Down", "J"]; context: Qt.ApplicationShortcut; enabled: !win.dialogOpen; onActivated: backend.select(Math.min(backend.remotes.length - 1, backend.current + 1)) }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            RemoteSidebar {
                Layout.fillHeight: true
                Layout.preferredWidth: 250
            }

            RemotePanel {
                Layout.fillWidth: true
                Layout.fillHeight: true
                archivesVisible: win.archivesVisible
                onBackUpRequested: win.backUp()
                onArchivesToggled: win.archivesVisible = !win.archivesVisible
            }
        }

        HelpOverlay {
            anchors.fill: parent
            visible: win.helpVisible
            onDismissed: win.helpVisible = false
        }
    }

    Dialog {
        id: firstRun
        anchors.centerIn: parent
        modal: true
        width: Math.min(520, win.width - 64)
        title: qsTr("First backup of %1").arg(backend.remote.name || "")
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("This downloads everything on %1 into %2. A dry run first shows how much that is without copying anything.")
                  .arg(backend.remote.name || "").arg(backend.remote.mirror || "")
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Cancel")
                flat: true
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Back up now")
                flat: true
                onClicked: { firstRun.close(); backend.run("backup") }
            }
            Button {
                text: qsTr("Dry run first")
                highlighted: true
                Material.foreground: theme.accentForeground
                onClicked: { firstRun.close(); backend.run("dryrun") }
            }
        }
        Shortcut { sequence: "Return"; enabled: firstRun.visible; onActivated: { firstRun.close(); backend.run("dryrun") } }
    }

    Dialog {
        id: quitConfirm
        anchors.centerIn: parent
        modal: true
        width: Math.min(460, win.width - 64)
        title: qsTr("Stop the running job?")
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Quitting cancels it. Files copied so far stay in the mirror; run the backup again to finish.")
        }
        footer: DialogButtonBox {
            Button {
                text: qsTr("Keep running")
                flat: true
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: qsTr("Cancel and quit")
                highlighted: true
                Material.foreground: theme.accentForeground
                onClicked: { backend.cancel(); Qt.quit() }
            }
        }
    }
}
