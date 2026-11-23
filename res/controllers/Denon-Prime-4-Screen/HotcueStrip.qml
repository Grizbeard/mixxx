// AI-generated (Claude): the deck's eight hot cue pads, in the cue colours;
// empty pads are dark, the playing one is outlined.
import QtQuick 2.15

import Mixxx 1.0 as Mixxx

Row {
    id: strip

    required property string group
    required property QtObject theme
    property int padSize: 22

    spacing: 4

    Repeater {
        model: 8
        delegate: Rectangle {
            id: pad

            required property int index
            readonly property int number: index + 1

            width: strip.padSize
            height: strip.padSize
            radius: 3
            color: status.value > 0 ? cueColor(colour.value) : strip.theme.panelRaised
            border.color: status.value === 2 ? strip.theme.text : "transparent"
            border.width: 2

            function cueColor(rgb) {
                const hex = Math.max(0, Math.round(rgb)).toString(16);
                return "#" + "000000".substring(hex.length) + hex;
            }

            Mixxx.ControlProxy {
                id: status
                group: strip.group
                key: "hotcue_" + pad.number + "_status"
            }
            Mixxx.ControlProxy {
                id: colour
                group: strip.group
                key: "hotcue_" + pad.number + "_color"
            }
            Text {
                anchors.centerIn: parent
                text: pad.number
                color: status.value > 0 ? "#101114" : strip.theme.faint
                font.pixelSize: strip.padSize * 0.6
                font.bold: true
            }
        }
    }
}
// End of AI-generated text.
