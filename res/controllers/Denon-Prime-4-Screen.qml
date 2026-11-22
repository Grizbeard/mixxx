// AI-generated (Claude): milestone-1 test scene for the PRIME 4 main touchscreen.
// Shows that Mixxx renders, encodes and sends frames: a clock, a frame
// counter that changes every frame, and each deck's track, BPM and position.
import QtQuick 2.15

import Mixxx 1.0 as Mixxx

Mixxx.ControllerScreen {
    id: root

    required property string screenId

    readonly property color background: "#101114"
    readonly property color panel: "#1c1e24"
    readonly property color text: "#f2f2f2"
    readonly property color dim: "#8a8f99"
    readonly property color accent: "#ff7a00"

    property int frameCount: 0
    property bool stopping: false

    init: function(controllerName, isDebug) {
        console.log(`PRIME 4 screen ${root.screenId} started for ${controllerName}`);
    }

    shutdown: function() {
        console.log(`PRIME 4 screen ${root.screenId} stopping`);
        root.stopping = true;
    }

    // Frames are encoded in C++ (Controller::acceptsScreenImages), so this is
    // never called; it is here so the mapping also loads on builds without it.
    transformFrame: function(input, timestamp) {
        return input;
    }

    width: 1280
    height: 800

    Rectangle {
        anchors.fill: parent
        color: root.background
    }

    // Header: title, clock and the frame counter.
    Rectangle {
        id: header
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: 90
        color: root.panel

        Text {
            anchors {
                left: parent.left
                leftMargin: 32
                verticalCenter: parent.verticalCenter
            }
            text: "MIXXX  ·  PRIME 4"
            color: root.accent
            font.pixelSize: 40
            font.bold: true
        }

        Text {
            id: clock
            anchors.centerIn: parent
            color: root.text
            font.pixelSize: 44
            font.family: "Consolas"
            text: Qt.formatTime(new Date(), "hh:mm:ss")
        }

        Text {
            anchors {
                right: parent.right
                rightMargin: 32
                verticalCenter: parent.verticalCenter
            }
            color: root.dim
            font.pixelSize: 28
            font.family: "Consolas"
            text: "frame " + root.frameCount
        }
    }

    Timer {
        interval: 100
        repeat: true
        running: true
        onTriggered: {
            root.frameCount += 1;
            clock.text = Qt.formatTime(new Date(), "hh:mm:ss");
        }
    }

    Row {
        anchors {
            left: parent.left
            right: parent.right
            top: header.bottom
            bottom: footer.top
            margins: 24
        }
        spacing: 24

        Repeater {
            model: ["[Channel1]", "[Channel2]"]

            delegate: Rectangle {
                id: deck

                required property string modelData
                required property int index
                property var player: Mixxx.PlayerManager.getPlayer(deck.modelData)

                width: (parent.width - 24) / 2
                height: parent.height
                radius: 12
                color: root.panel

                Mixxx.ControlProxy {
                    id: bpm
                    group: deck.modelData
                    key: "bpm"
                }
                Mixxx.ControlProxy {
                    id: playing
                    group: deck.modelData
                    key: "play"
                }
                Mixxx.ControlProxy {
                    id: position
                    group: deck.modelData
                    key: "playposition"
                }
                Mixxx.ControlProxy {
                    group: deck.modelData
                    key: "track_loaded"
                    onValueChanged: deck.player = Mixxx.PlayerManager.getPlayer(deck.modelData)
                }

                Column {
                    anchors {
                        fill: parent
                        margins: 28
                    }
                    spacing: 18

                    Text {
                        text: "DECK " + (deck.index + 1)
                        color: playing.value ? root.accent : root.dim
                        font.pixelSize: 30
                        font.bold: true
                    }
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: deck.player && deck.player.title ? deck.player.title : "No track loaded"
                        color: root.text
                        font.pixelSize: 40
                    }
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: deck.player && deck.player.artist ? deck.player.artist : ""
                        color: root.dim
                        font.pixelSize: 30
                    }
                    Text {
                        text: bpm.value > 0 ? bpm.value.toFixed(2) + " BPM" : "--- BPM"
                        color: root.text
                        font.pixelSize: 64
                        font.family: "Consolas"
                    }
                    Rectangle {
                        width: parent.width
                        height: 24
                        radius: 4
                        color: "#2a2d35"
                        Rectangle {
                            width: parent.width * Math.max(0, Math.min(1, position.value))
                            height: parent.height
                            radius: 4
                            color: root.accent
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        id: footer
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height: 60
        color: root.panel

        Text {
            anchors.centerIn: parent
            text: root.stopping ? "Mixxx closed the screen" : "Rendered by Mixxx · touches are logged to mixxx.log"
            color: root.dim
            font.pixelSize: 24
        }
    }
}
// End of AI-generated text.
