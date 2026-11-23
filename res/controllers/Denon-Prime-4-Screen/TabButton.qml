// AI-generated (Claude): a header tab for fingers: lit when selected,
// fires on release inside.
import QtQuick 2.15

Rectangle {
    id: tab

    required property string label
    required property QtObject theme
    property bool selected: false
    signal tapped()

    width: Math.max(120, labelText.implicitWidth + 36)
    height: 46
    radius: 6
    color: area.pressed ? theme.accent : (selected ? theme.panelRaised : "transparent")
    border.color: selected ? theme.accent : theme.faint
    border.width: 2

    Text {
        id: labelText
        anchors.centerIn: parent
        text: tab.label
        color: area.pressed ? "#101114" : (tab.selected ? tab.theme.text : tab.theme.dim)
        font.pixelSize: 20
        font.bold: true
    }
    MouseArea {
        id: area
        anchors.fill: parent
        onClicked: tab.tapped()
    }
}
// End of AI-generated text.
