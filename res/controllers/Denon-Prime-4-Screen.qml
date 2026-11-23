// AI-generated (Claude): the Denon PRIME 4 main touchscreen.
// Pages: DECKS (2 big decks that follow the unit's deck layers, or all 4),
// LIBRARY and SPATIAL (to come). The components live in
// res/controllers/Denon-Prime-4-Screen/. Mixxx loads this scene as if it were
// in res/qml/, so that folder is imported as "../controllers/...".
import QtQuick 2.15

import Mixxx 1.0 as Mixxx

import "../controllers/Denon-Prime-4-Screen" as P4

Mixxx.ControllerScreen {
    id: root

    required property string screenId

    // Waveform zoom: 1 is the closest (fastest scrolling); Mixxx's skins default to 3.
    readonly property real waveformZoom: 3.0

    property string page: "decks"   // "decks", "library", "spatial"
    property bool fourDecks: false
    // The decks the unit's left (1 or 3) and right (2 or 4) sides control.
    property int leftDeck: 1
    property int rightDeck: 2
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

    P4.Theme {
        id: appTheme
    }

    // The PRIME 4 mapping announces a deck-layer switch by writing 0 to the
    // newly controlled deck's waveform_zoom_set_default (a push button, so
    // every write signals, even with an unchanged value).
    Repeater {
        model: 4
        delegate: Item {
            id: layerWatch
            required property int index
            Mixxx.ControlProxy {
                group: "[Channel" + (layerWatch.index + 1) + "]"
                key: "waveform_zoom_set_default"
                onValueChanged: (value) => {
                    if (value !== 0) {
                        return;
                    }
                    const deckNumber = layerWatch.index + 1;
                    if (deckNumber % 2 === 1) {
                        root.leftDeck = deckNumber;
                    } else {
                        root.rightDeck = deckNumber;
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: appTheme.background
    }

    // --- Header ---------------------------------------------------------------
    Rectangle {
        id: header
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: 58
        color: appTheme.panel

        Row {
            anchors {
                left: parent.left
                leftMargin: 8
                verticalCenter: parent.verticalCenter
            }
            spacing: 8
            P4.TabButton {
                label: "DECKS"
                theme: appTheme
                selected: root.page === "decks"
                onTapped: root.page = "decks"
            }
            P4.TabButton {
                label: "LIBRARY"
                theme: appTheme
                selected: root.page === "library"
                onTapped: root.page = "library"
            }
            P4.TabButton {
                label: "SPATIAL"
                theme: appTheme
                selected: root.page === "spatial"
                onTapped: root.page = "spatial"
            }
        }

        Text {
            id: clock
            anchors.centerIn: parent
            color: appTheme.text
            font.pixelSize: 32
            font.family: appTheme.mono
            text: root.stopping ? "" : Qt.formatTime(new Date(), "hh:mm")
            Timer {
                interval: 1000
                repeat: true
                running: true
                onTriggered: clock.text = Qt.formatTime(new Date(), "hh:mm")
            }
        }

        Row {
            visible: root.page === "decks"
            anchors {
                right: parent.right
                rightMargin: 8
                verticalCenter: parent.verticalCenter
            }
            spacing: 8
            P4.TabButton {
                label: "2 DECKS"
                theme: appTheme
                selected: !root.fourDecks
                onTapped: root.fourDecks = false
            }
            P4.TabButton {
                label: "4 DECKS"
                theme: appTheme
                selected: root.fourDecks
                onTapped: root.fourDecks = true
            }
        }
    }

    // --- DECKS page -----------------------------------------------------------
    Item {
        id: decksPage
        visible: root.page === "decks"
        anchors {
            left: parent.left
            right: parent.right
            top: header.bottom
            bottom: parent.bottom
            margins: 8
        }

        readonly property real gap: 8
        readonly property int slots: root.fourDecks ? 4 : 2
        readonly property real slotHeight: (height - gap * (slots - 1)) / slots

        // Which slot (row) a deck occupies, or -1 if hidden.
        function slotOf(deckNumber) {
            if (root.fourDecks) {
                return deckNumber - 1;
            }
            if (deckNumber === root.leftDeck) {
                return 0;
            }
            if (deckNumber === root.rightDeck) {
                return 1;
            }
            return -1;
        }

        Repeater {
            model: 4
            delegate: P4.DeckPanel {
                required property int index
                readonly property int slot: decksPage.slotOf(index + 1)

                number: index + 1
                theme: appTheme
                compact: root.fourDecks
                active: (index + 1) === root.leftDeck || (index + 1) === root.rightDeck
                waveformZoom: root.waveformZoom
                visible: slot >= 0
                x: 0
                y: Math.max(0, slot) * (decksPage.slotHeight + decksPage.gap)
                width: decksPage.width
                height: decksPage.slotHeight
            }
        }
    }

    // --- LIBRARY page ------------------------------------------------------------
    P4.LibraryPage {
        visible: root.page === "library"
        anchors {
            left: parent.left
            right: parent.right
            top: header.bottom
            bottom: parent.bottom
            margins: 8
        }
        theme: appTheme
        leftDeck: root.leftDeck
        rightDeck: root.rightDeck
    }

    // --- SPATIAL page (later step) --------------------------------------------
    Rectangle {
        visible: root.page === "spatial"
        anchors {
            left: parent.left
            right: parent.right
            top: header.bottom
            bottom: parent.bottom
            margins: 8
        }
        radius: 6
        color: appTheme.panel
        Text {
            anchors.centerIn: parent
            text: "Spatial / FX: later step"
            color: appTheme.dim
            font.pixelSize: 28
        }
    }
}
// End of AI-generated text.
