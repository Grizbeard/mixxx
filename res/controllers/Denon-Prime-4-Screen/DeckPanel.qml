// AI-generated (Claude): one deck on the PRIME 4 screen: an info bar (cover,
// title, artist, key, BPM, tempo, time left, status flags, hot cues) over a
// scrolling waveform. `compact` is the 4-deck layout: one line of info and a
// thinner waveform. One panel exists per deck; the page only moves and shows
// them, because a waveform's renderers stay bound to the deck they started on.
import QtQuick 2.15

import Mixxx 1.0 as Mixxx
import Mixxx.Controls 1.0 as MixxxControls

Item {
    id: deck

    required property int number          // 1-4
    required property QtObject theme
    property bool compact: false
    property bool active: false            // the unit currently controls this deck
    property real waveformZoom: 3.0

    readonly property string group: "[Channel" + number + "]"
    readonly property color deckColor: theme.deckColor(number)
    property var player: Mixxx.PlayerManager.getPlayer(deck.group)

    readonly property bool loaded: trackLoaded.value > 0
    readonly property real remaining: Math.max(0, duration.value * (1 - Math.min(1, Math.max(0, position.value))))
    readonly property real tempoPercent: rate.value * rateRange.value * rateDir.value * 100

    function formatTime(seconds) {
        const tenths = Math.floor(seconds * 10);
        const minutes = Math.floor(tenths / 600);
        const rest = (tenths % 600) / 10;
        return minutes + ":" + (rest < 10 ? "0" : "") + rest.toFixed(1);
    }

    Mixxx.ControlProxy {
        id: trackLoaded
        group: deck.group
        key: "track_loaded"
        onValueChanged: deck.player = Mixxx.PlayerManager.getPlayer(deck.group)
    }
    Mixxx.ControlProxy { id: bpm; group: deck.group; key: "bpm" }
    Mixxx.ControlProxy { id: playing; group: deck.group; key: "play" }
    Mixxx.ControlProxy { id: position; group: deck.group; key: "playposition" }
    Mixxx.ControlProxy { id: duration; group: deck.group; key: "duration" }
    Mixxx.ControlProxy { id: rate; group: deck.group; key: "rate" }
    Mixxx.ControlProxy { id: rateRange; group: deck.group; key: "rateRange" }
    Mixxx.ControlProxy { id: rateDir; group: deck.group; key: "rate_dir" }
    Mixxx.ControlProxy { id: sync; group: deck.group; key: "sync_enabled" }
    Mixxx.ControlProxy { id: leader; group: deck.group; key: "sync_leader" }
    Mixxx.ControlProxy { id: keylock; group: deck.group; key: "keylock" }
    Mixxx.ControlProxy { id: loop; group: deck.group; key: "loop_enabled" }
    Mixxx.ControlProxy { id: slip; group: deck.group; key: "slip_enabled" }
    Mixxx.ControlProxy { id: endOfTrack; group: deck.group; key: "end_of_track" }

    // --- Info bar -----------------------------------------------------------
    Rectangle {
        id: info
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: deck.compact ? 44 : 104
        radius: 6
        color: deck.theme.panel
        border.color: deck.active ? deck.deckColor : "transparent"
        border.width: 2

        // Deck number
        Rectangle {
            id: badge
            anchors {
                left: parent.left
                leftMargin: 6
                verticalCenter: parent.verticalCenter
            }
            width: deck.compact ? 34 : 44
            height: deck.compact ? 34 : 92
            radius: 4
            color: deck.active ? deck.deckColor : deck.theme.panelRaised
            Text {
                anchors.centerIn: parent
                text: deck.number
                color: deck.active ? "#101114" : deck.theme.dim
                font.pixelSize: deck.compact ? 22 : 34
                font.bold: true
            }
        }

        // Cover art (full layout only)
        Rectangle {
            id: cover
            visible: !deck.compact
            anchors {
                left: badge.right
                leftMargin: 8
                verticalCenter: parent.verticalCenter
            }
            width: deck.compact ? 0 : 92
            height: 92
            color: deck.theme.panelRaised
            Image {
                anchors.fill: parent
                visible: deck.loaded
                source: deck.loaded && deck.player ? deck.player.coverArtUrl : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                sourceSize.width: 184
                sourceSize.height: 184
            }
        }

        // Title and artist
        Column {
            anchors {
                left: deck.compact ? badge.right : cover.right
                leftMargin: 12
                right: numbers.left
                rightMargin: 12
                verticalCenter: parent.verticalCenter
            }
            spacing: deck.compact ? 0 : 2
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: deck.loaded && deck.player ? deck.player.title : "No track loaded"
                color: deck.loaded ? deck.theme.text : deck.theme.dim
                font.pixelSize: deck.compact ? 22 : 30
                font.bold: deck.loaded
            }
            Text {
                visible: !deck.compact
                width: parent.width
                elide: Text.ElideRight
                text: deck.loaded && deck.player ? deck.player.artist : ""
                color: deck.theme.dim
                font.pixelSize: 22
            }
            Row {
                visible: !deck.compact
                spacing: 6
                topPadding: 4
                FlagBadge { label: "SYNC"; lit: sync.value > 0; litColor: deck.theme.on; theme: deck.theme }
                FlagBadge { label: "LEAD"; lit: leader.value > 0; visible: leader.value > 0; litColor: deck.theme.on; theme: deck.theme }
                FlagBadge { label: "KEYLOCK"; lit: keylock.value > 0; litColor: deck.theme.left; theme: deck.theme }
                FlagBadge { label: "LOOP"; lit: loop.value > 0; litColor: deck.theme.on; theme: deck.theme }
                FlagBadge { label: "SLIP"; lit: slip.value > 0; visible: slip.value > 0; litColor: deck.theme.accent; theme: deck.theme }
                HotcueStrip {
                    group: deck.group
                    theme: deck.theme
                    padSize: 22
                }
            }
        }

        // Key, BPM, tempo, time left
        Row {
            id: numbers
            anchors {
                right: parent.right
                rightMargin: 12
                verticalCenter: parent.verticalCenter
            }
            spacing: deck.compact ? 18 : 22

            Column {
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    anchors.right: parent.right
                    text: deck.loaded && deck.player && deck.player.keyText ? deck.player.keyText : "--"
                    color: deck.theme.text
                    font.pixelSize: deck.compact ? 22 : 30
                    font.family: deck.theme.mono
                }
                Text {
                    visible: !deck.compact
                    anchors.right: parent.right
                    text: "KEY"
                    color: deck.theme.dim
                    font.pixelSize: 14
                }
            }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    anchors.right: parent.right
                    text: bpm.value > 0 ? bpm.value.toFixed(deck.compact ? 1 : 2) : "---.--"
                    color: deck.theme.text
                    font.pixelSize: deck.compact ? 24 : 38
                    font.family: deck.theme.mono
                    font.bold: true
                }
                Text {
                    visible: !deck.compact
                    anchors.right: parent.right
                    text: (deck.tempoPercent >= 0 ? "+" : "") + deck.tempoPercent.toFixed(2) + "%"
                    color: Math.abs(deck.tempoPercent) < 0.005 ? deck.theme.dim : deck.theme.text
                    font.pixelSize: 18
                    font.family: deck.theme.mono
                }
            }
            Column {
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    anchors.right: parent.right
                    text: deck.loaded ? "-" + deck.formatTime(deck.remaining) : "-:--.-"
                    // Red in the last 30 seconds, like the waveform's end-of-track warning.
                    color: deck.loaded && deck.remaining < 30 ? deck.theme.warn : deck.theme.text
                    font.pixelSize: deck.compact ? 24 : 38
                    font.family: deck.theme.mono
                    font.bold: true
                }
                Text {
                    visible: !deck.compact
                    anchors.right: parent.right
                    text: deck.loaded ? deck.formatTime(duration.value) : ""
                    color: deck.theme.dim
                    font.pixelSize: 18
                    font.family: deck.theme.mono
                }
            }
        }

        // Track progress along the bottom edge
        Rectangle {
            visible: deck.loaded
            anchors {
                left: parent.left
                bottom: parent.bottom
                leftMargin: 2
            }
            width: (parent.width - 4) * Math.max(0, Math.min(1, position.value))
            height: 3
            color: deck.deckColor
        }
    }

    // --- Scrolling waveform -------------------------------------------------
    MixxxControls.WaveformDisplay {
        anchors {
            left: parent.left
            right: parent.right
            top: info.bottom
            topMargin: 4
            bottom: parent.bottom
        }
        group: deck.group
        zoom: deck.waveformZoom
        backgroundColor: "#000000"

        Mixxx.WaveformRendererEndOfTrack {
            color: '#ff4d4d'
            endOfTrackWarningTime: 30
        }
        Mixxx.WaveformRendererMarkRange {
            Mixxx.WaveformMarkRange {
                startControl: "loop_start_position"
                endControl: "loop_end_position"
                enabledControl: "loop_enabled"
                color: '#00b400'
                opacity: 0.6
                disabledColor: '#FFFFFF'
                disabledOpacity: 0.3
            }
        }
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
        // Stem tracks are drawn by this one; the RGB renderer skips them.
        Mixxx.WaveformRendererStem {
            gainAll: 1.0
            splitStemTracks: false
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
// End of AI-generated text.
