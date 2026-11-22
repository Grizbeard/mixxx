// AI-generated (Claude): milestone-2 test scene for the PRIME 4 main touchscreen.
// Two scrolling waveforms change most of the screen on every frame while the
// decks play, which is the worst case for the frame encoder and the device.
// The header clock and frame counter show the scene is live.
import QtQuick 2.15

import Mixxx 1.0 as Mixxx
import Mixxx.Controls 1.0 as MixxxControls

Mixxx.ControllerScreen {
    id: root

    required property string screenId

    readonly property color background: "#101114"
    readonly property color panel: "#1c1e24"
    readonly property color text: "#f2f2f2"
    readonly property color dim: "#8a8f99"
    readonly property color accent: "#ff7a00"

    // Waveform zoom: 1 is the closest (fastest scrolling), Mixxx's skins
    // default to 3. Further out scrolls slower, which also looks smoother at
    // the screen's 30 fps.
    readonly property real waveformZoom: 3.0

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

    Component {
        id: deckView

        Item {
        id: deck

        required property string modelData
        required property int index
        readonly property string group: modelData
        readonly property int number: index + 1
        width: decks.width
        height: (decks.height - decks.spacing) / 2
        property var player: Mixxx.PlayerManager.getPlayer(deck.group)

        Mixxx.ControlProxy {
            id: bpm
            group: deck.group
            key: "bpm"
        }
        Mixxx.ControlProxy {
            id: playing
            group: deck.group
            key: "play"
        }
        Mixxx.ControlProxy {
            id: position
            group: deck.group
            key: "playposition"
        }
        Mixxx.ControlProxy {
            group: deck.group
            key: "track_loaded"
            onValueChanged: (value) => {
                deck.player = Mixxx.PlayerManager.getPlayer(deck.group);
                console.log(`PRIME 4 screen: ${deck.group} track_loaded=${value} title="${deck.player ? deck.player.title : "?"}" waveform player=${waveform.player ? "set" : "null"}`);
            }
        }

        Rectangle {
            id: info
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
            }
            height: 84
            radius: 8
            color: root.panel

            Text {
                id: label
                anchors {
                    left: parent.left
                    leftMargin: 20
                    verticalCenter: parent.verticalCenter
                }
                text: "DECK " + deck.number
                color: playing.value ? root.accent : root.dim
                font.pixelSize: 26
                font.bold: true
            }
            Column {
                anchors {
                    left: label.right
                    leftMargin: 24
                    right: bpmText.left
                    rightMargin: 24
                    verticalCenter: parent.verticalCenter
                }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: deck.player && deck.player.title ? deck.player.title : "No track loaded"
                    color: root.text
                    font.pixelSize: 30
                }
                Text {
                    width: parent.width
                    elide: Text.ElideRight
                    text: deck.player && deck.player.artist ? deck.player.artist : ""
                    color: root.dim
                    font.pixelSize: 22
                }
            }
            Text {
                id: bpmText
                anchors {
                    right: parent.right
                    rightMargin: 20
                    verticalCenter: parent.verticalCenter
                }
                text: bpm.value > 0 ? bpm.value.toFixed(2) : "---.--"
                color: root.text
                font.pixelSize: 44
                font.family: "Consolas"
            }
            Rectangle {
                anchors {
                    left: parent.left
                    bottom: parent.bottom
                }
                width: parent.width * Math.max(0, Math.min(1, position.value))
                height: 4
                color: root.accent
            }
        }

        MixxxControls.WaveformDisplay {
            anchors {
                left: parent.left
                right: parent.right
                top: info.bottom
                topMargin: 6
                bottom: parent.bottom
            }
            id: waveform
            group: deck.group
            zoom: root.waveformZoom
            backgroundColor: "#000000"
            Component.onCompleted: console.log(`PRIME 4 screen: waveform for ${deck.group} created, player=${waveform.player ? "set" : "null"}, size ${width}x${height}`)

            Mixxx.WaveformRendererRGB {
                axesColor: '#a1a1a1a1'
                lowColor: '#ff2154d7'
                midColor: '#cfb26606'
                highColor: '#e5029c5c'
                gainAll: 1.0
                gainLow: 1.0
                gainMid: 1.0
                gainHigh: 1.0
            }
            Mixxx.WaveformRendererBeat {
                color: '#a1a1a1a1'
            }
            Mixxx.WaveformRendererMark {
                playMarkerColor: 'cyan'
                playMarkerBackground: 'orange'
                defaultMark: Mixxx.WaveformMark {
                    align: "bottom|right"
                    color: "#00d9ff"
                    textColor: "#1a1a1a"
                    text: " %1 "
                }
                Mixxx.WaveformMark {
                    control: "cue_point"
                    text: 'CUE'
                    align: 'top|right'
                    color: 'red'
                    textColor: '#1a1a1a'
                }
            }
        }
        }
    }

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
        height: 64
        color: root.panel

        Text {
            anchors {
                left: parent.left
                leftMargin: 24
                verticalCenter: parent.verticalCenter
            }
            text: "MIXXX  ·  PRIME 4"
            color: root.accent
            font.pixelSize: 32
            font.bold: true
        }
        Text {
            id: clock
            anchors.centerIn: parent
            color: root.text
            font.pixelSize: 36
            font.family: "Consolas"
            text: Qt.formatTime(new Date(), "hh:mm:ss")
        }
        Text {
            anchors {
                right: parent.right
                rightMargin: 24
                verticalCenter: parent.verticalCenter
            }
            color: root.dim
            font.pixelSize: 24
            font.family: "Consolas"
            text: root.stopping ? "closed" : "frame " + root.frameCount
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

    Column {
        id: decks
        anchors {
            left: parent.left
            right: parent.right
            top: header.bottom
            bottom: parent.bottom
            margins: 12
        }
        spacing: 12

        Repeater {
            model: ["[Channel1]", "[Channel2]"]
            delegate: deckView
        }
    }
}
// End of AI-generated text.
