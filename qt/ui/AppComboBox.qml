import QtQuick
import QtQuick.Controls

ComboBox {
    id: root
    readonly property var pal: themeManager.colors
    // 当前鼠标悬停的下拉项下标（-1 表示未悬停任何项），供外部在选项上悬停时显示说明
    property int hoveredItemIndex: -1
    implicitHeight: 34
    font.family: "Microsoft YaHei UI"
    font.pixelSize: 12
    hoverEnabled: true

    background: Rectangle {
        color: pal.bgInput
        border.width: 1
        border.color: (root.hovered || root.popup.visible) ? pal.borderHover : pal.borderMain
        radius: 8
        Behavior on border.color { ColorAnimation { duration: 100 } }
    }

    contentItem: Text {
        leftPadding: 12
        rightPadding: 26
        text: root.displayText
        font: root.font
        color: pal.textMain
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Text {
        x: root.width - width - 10
        y: (root.height - height) / 2
        text: "\uE70D"
        font.family: "Segoe MDL2 Assets"
        font.pixelSize: 8
        color: pal.textMuted
    }

    delegate: ItemDelegate {
        width: root.width
        height: 32
        highlighted: root.highlightedIndex === index
        HoverHandler {
            onHoveredChanged: {
                if (hovered)
                    root.hoveredItemIndex = index
                else if (root.hoveredItemIndex === index)
                    root.hoveredItemIndex = -1
            }
        }
        background: Rectangle {
            color: highlighted ? pal.accentSoft : "transparent"
            radius: 6
        }
        contentItem: Text {
            text: {
                if (root.textRole && modelData && typeof modelData === "object" && modelData[root.textRole] !== undefined)
                    return modelData[root.textRole]
                return modelData
            }
            font: root.font
            color: pal.textMain
            verticalAlignment: Text.AlignVCenter
            leftPadding: 10
        }
    }

    popup: Popup {
        y: root.height + 4
        width: root.width
        implicitHeight: Math.min(contentItem.implicitHeight + 8, 240)
        padding: 4
        background: Rectangle {
            color: pal.bgCard
            border.color: pal.borderLight
            border.width: 1
            radius: 8
        }
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator { }
        }
    }
}
