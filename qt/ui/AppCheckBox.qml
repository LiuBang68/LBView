import QtQuick
import QtQuick.Controls

CheckBox {
    id: root
    readonly property var pal: themeManager.colors
    spacing: 7
    font.family: "Microsoft YaHei UI"
    font.pixelSize: 12
    hoverEnabled: true

    indicator: Rectangle {
        implicitWidth: 16
        implicitHeight: 16
        x: root.leftPadding
        y: root.topPadding + (root.availableHeight - height) / 2
        radius: 4
        color: root.checked ? pal.accent : pal.bgInput
        border.width: 1
        border.color: root.checked ? pal.accent : (root.hovered ? pal.borderHover : pal.borderMain)
        Behavior on color { ColorAnimation { duration: 90 } }

        Text {
            anchors.centerIn: parent
            visible: root.checked
            text: "\uE73E"
            font.family: "Segoe MDL2 Assets"
            font.pixelSize: 9
            color: pal.onAccent
        }
    }

    contentItem: Text {
        text: root.text
        font: root.font
        color: pal.textSub
        leftPadding: root.indicator.width + root.spacing
        verticalAlignment: Text.AlignVCenter
    }
}
