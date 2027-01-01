import QtQuick
import QtQuick.Controls

TextField {
    id: root
    readonly property var pal: themeManager.colors
    implicitHeight: 34
    font.family: "Microsoft YaHei UI"
    font.pixelSize: 12
    color: pal.textMain
    placeholderTextColor: pal.placeholder
    selectionColor: pal.accent
    selectedTextColor: pal.onAccent
    leftPadding: 12
    rightPadding: 10
    verticalAlignment: TextInput.AlignVCenter

    background: Rectangle {
        color: pal.bgInput
        border.width: 1
        border.color: root.activeFocus ? pal.borderHover : pal.borderMain
        radius: 8
        Behavior on border.color { ColorAnimation { duration: 100 } }
    }
}
