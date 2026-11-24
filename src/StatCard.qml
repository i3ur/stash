import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One "last run" figure: when it ran, whether it worked, what it did.
Rectangle {
    id: card
    property string title
    property string value
    property string detail
    property var good: undefined   // true, false, or unknown

    implicitHeight: column.implicitHeight + 28
    radius: theme.radius
    color: "#141417"

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 14
        spacing: 4
        RowLayout {
            spacing: 6
            Rectangle {
                width: 8; height: 8; radius: 4
                visible: card.good !== undefined
                color: card.good ? "#4caf50" : "#ef5350"
            }
            Label { text: card.title; opacity: 0.6; font.pixelSize: 12 }
        }
        Label {
            Layout.fillWidth: true
            text: card.value
            font.pixelSize: 18
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            text: card.detail
            opacity: 0.6
            font.pixelSize: 12
            elide: Text.ElideMiddle
        }
    }
}
