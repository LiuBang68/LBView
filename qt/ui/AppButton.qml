import QtQuick
import QtQuick.Controls

Button {
    id: root
    property string variant: "ghost"
    property string glyph: ""
    property string label: ""
    property int fontSize: (variant === "primary" || variant === "danger" || variant === "success") ? 13 : 11
    readonly property var pal: themeManager.colors

    hoverEnabled: true
    padding: 0
    opacity: enabled ? 1.0 : 0.45

    implicitHeight: {
        if (variant === "primary" || variant === "danger" || variant === "success") return 38
        if (variant === "win") return 30
        if (variant === "icon") return 30
        return 27
    }
    implicitWidth: {
        if (variant === "win") return 36
        if (variant === "icon") return Math.max(30, contentRow.implicitWidth + 18)
        return Math.max(40, contentRow.implicitWidth + 24)
    }

    background: Rectangle {
        radius: {
            if (variant === "primary" || variant === "danger" || variant === "success") return 9
            if (variant === "win") return 6
            return 7
        }
        color: {
            if (variant === "primary") return root.hovered ? pal.accentHover : pal.accent
            if (variant === "success") return root.hovered ? pal.greenHover : pal.green
            if (variant === "danger") return root.hovered ? pal.redHover : pal.red
            if (variant === "softGreen") return root.hovered ? pal.greenSoftBorder : pal.greenSoftBg
            if (variant === "ghost") return root.hovered ? pal.ghostHoverBg : pal.ghostBg
            if (variant === "win") return root.hovered ? (root.objectName === "closeBtn" ? pal.winCloseHover : pal.winHoverBg) : "transparent"
            return root.hovered ? pal.iconHoverBg : "transparent"
        }
        border.width: (variant === "ghost" || variant === "softGreen") ? 1 : 0
        border.color: variant === "softGreen" ? pal.greenSoftBorder : (root.hovered ? pal.borderHover : pal.ghostBorder)
        Behavior on color { ColorAnimation { duration: 90 } }
    }

    Row {
        id: contentRow
        spacing: 6
        anchors.centerIn: parent

        Text {
            visible: root.glyph !== ""
            text: root.glyph
            font.family: "Segoe MDL2 Assets"
            font.pixelSize: (root.variant === "primary" || root.variant === "danger" || root.variant === "success") ? 13 : 10
            color: {
                if (root.variant === "primary") return pal.onAccent
                if (root.variant === "success") return pal.onGreen
                if (root.variant === "danger") return pal.onRed
                if (root.variant === "softGreen") return pal.greenSoftText
                if (root.variant === "win") return (root.hovered && root.objectName === "closeBtn") ? "#FFFFFF" : (root.hovered ? pal.ghostIconHover : pal.ghostIcon)
                if (root.variant === "icon") return root.hovered ? pal.ghostIconHover : pal.ghostIcon
                return pal.ghostText
            }
            anchors.verticalCenter: parent.verticalCenter
        }

        Text {
            visible: root.label !== ""
            text: root.label
            font.family: "Microsoft YaHei UI"
            font.pixelSize: root.fontSize
            font.weight: (root.variant === "primary" || root.variant === "danger" || root.variant === "success") ? Font.DemiBold : Font.Normal
            color: {
                if (root.variant === "primary") return pal.onAccent
                if (root.variant === "success") return pal.onGreen
                if (root.variant === "danger") return pal.onRed
                if (root.variant === "softGreen") return pal.greenSoftText
                return pal.ghostText
            }
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
