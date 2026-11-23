// AI-generated (Claude): a small status label (SYNC, LOOP, ...) that lights up.
import QtQuick 2.15

Rectangle {
    id: badge

    required property string label
    required property QtObject theme
    property bool lit: false
    property color litColor: theme.on

    width: labelText.implicitWidth + 14
    height: 22
    radius: 3
    color: lit ? litColor : theme.panelRaised

    Text {
        id: labelText
        anchors.centerIn: parent
        text: badge.label
        color: badge.lit ? "#101114" : badge.theme.faint
        font.pixelSize: 13
        font.bold: true
    }
}
// End of AI-generated text.
