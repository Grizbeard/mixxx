// AI-generated (Claude): the LIBRARY page of the PRIME 4 screen. It mirrors
// the track list open in Mixxx's main library (any crate, playlist or search)
// through the "libraryMirror" context property. The selected row is shared
// with Mixxx: tapping a row selects it there, the unit's browse knob moves it
// here, and the unit's LOAD buttons load it as usual. The SOURCES pane mirrors
// Mixxx's sidebar; it opens when Mixxx's focus moves to the sidebar (the
// unit's BACK button) or from the SOURCES button.
import QtQuick 2.15

import Mixxx 1.0 as Mixxx

Item {
    id: page

    required property QtObject theme
    property int leftDeck: 1
    property int rightDeck: 2

    // Absent in tests, where no library is registered.
    readonly property var mirror: typeof libraryMirror !== "undefined" ? libraryMirror : null
    readonly property int selectedRow: mirror ? mirror.selectedRow : -1

    // [Library],focused_widget: 2 is the sidebar (see FocusWidget in library_decl.h).
    Mixxx.ControlProxy {
        id: focusedWidget
        group: "[Library]"
        key: "focused_widget"
    }
    readonly property bool sidebarFocused: focusedWidget.value === 2
    property bool sourcesByTouch: false
    readonly property bool sourcesOpen: sidebarFocused || sourcesByTouch

    // Only poll the main library while the page is on screen.
    onVisibleChanged: {
        if (mirror) {
            mirror.active = visible;
        }
    }
    Component.onCompleted: {
        if (mirror) {
            mirror.active = visible;
        }
    }

    // Keep the selection in view when the unit's browse knob moves it.
    onSelectedRowChanged: {
        if (selectedRow >= 0 && selectedRow < list.count) {
            list.positionViewAtIndex(selectedRow, ListView.Contain);
        }
    }

    // --- Track list -----------------------------------------------------------
    Rectangle {
        id: listFrame
        anchors {
            left: parent.left
            top: parent.top
            bottom: parent.bottom
            right: side.left
            rightMargin: 8
        }
        radius: 6
        color: page.theme.panel
        clip: true

        Text {
            visible: !page.mirror || !page.mirror.available
            anchors.centerIn: parent
            width: parent.width - 80
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: "Open a track list in Mixxx's library\n(Tracks, a crate, a playlist or a search)"
            color: page.theme.dim
            font.pixelSize: 26
        }

        ListView {
            id: list
            anchors.fill: parent
            anchors.margins: 4
            model: page.mirror
            boundsBehavior: Flickable.StopAtBounds
            maximumFlickVelocity: 6000
            flickDeceleration: 2500
            onCountChanged: {
                if (page.selectedRow >= 0 && page.selectedRow < count) {
                    positionViewAtIndex(page.selectedRow, ListView.Center);
                }
            }

            delegate: Rectangle {
                id: row

                required property int index
                required property string artist
                required property string title
                required property string bpm
                required property string key
                required property string duration
                required property color trackColor

                readonly property bool selected: index === page.selectedRow

                width: ListView.view.width
                height: 58
                color: selected ? "#3a2a16" : (index % 2 ? page.theme.panel : "#20232a")
                border.color: selected ? page.theme.accent : "transparent"
                border.width: 2

                Rectangle {
                    // Track colour stripe
                    anchors {
                        left: parent.left
                        top: parent.top
                        bottom: parent.bottom
                        margins: 4
                    }
                    width: 6
                    radius: 2
                    color: row.trackColor.a > 0 ? row.trackColor : "transparent"
                }
                Column {
                    anchors {
                        left: parent.left
                        leftMargin: 18
                        right: numbers.left
                        rightMargin: 12
                        verticalCenter: parent.verticalCenter
                    }
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: row.title
                        color: page.theme.text
                        font.pixelSize: 22
                        font.bold: row.selected
                    }
                    Text {
                        width: parent.width
                        elide: Text.ElideRight
                        text: row.artist
                        color: page.theme.dim
                        font.pixelSize: 17
                    }
                }
                Row {
                    id: numbers
                    anchors {
                        right: parent.right
                        rightMargin: 14
                        verticalCenter: parent.verticalCenter
                    }
                    spacing: 14
                    Text {
                        width: 70
                        horizontalAlignment: Text.AlignRight
                        text: row.bpm
                        color: page.theme.text
                        font.pixelSize: 20
                        font.family: page.theme.mono
                    }
                    Text {
                        width: 50
                        horizontalAlignment: Text.AlignRight
                        text: row.key
                        color: page.theme.text
                        font.pixelSize: 20
                        font.family: page.theme.mono
                    }
                    Text {
                        width: 66
                        horizontalAlignment: Text.AlignRight
                        text: row.duration
                        color: page.theme.dim
                        font.pixelSize: 20
                        font.family: page.theme.mono
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: page.mirror.selectRow(row.index)
                }
            }
        }

        // Scroll position along the right edge
        Rectangle {
            visible: list.contentHeight > list.height
            anchors.right: parent.right
            anchors.rightMargin: 2
            y: list.visibleArea.yPosition * parent.height
            width: 5
            height: Math.max(30, list.visibleArea.heightRatio * parent.height)
            radius: 2
            color: page.theme.faint
        }
    }

    // --- Sources pane (Mixxx's sidebar) -----------------------------------------
    Rectangle {
        id: sourcesPane
        visible: page.sourcesOpen
        anchors {
            left: listFrame.left
            top: listFrame.top
            bottom: listFrame.bottom
        }
        width: Math.min(560, listFrame.width)
        radius: 6
        color: "#15171c"
        border.color: page.theme.accent
        border.width: 2
        clip: true
        z: 10

        readonly property var sources: page.mirror ? page.mirror.sources : []
        readonly property int current: page.mirror ? page.mirror.currentSource : -1

        onCurrentChanged: {
            if (current >= 0 && current < sourcesList.count) {
                sourcesList.positionViewAtIndex(current, ListView.Contain);
            }
        }
        onVisibleChanged: {
            if (visible && current >= 0 && current < sourcesList.count) {
                sourcesList.positionViewAtIndex(current, ListView.Center);
            }
        }

        ListView {
            id: sourcesList
            anchors.fill: parent
            anchors.margins: 4
            model: sourcesPane.sources
            boundsBehavior: Flickable.StopAtBounds
            maximumFlickVelocity: 6000

            delegate: Rectangle {
                id: source

                required property int index
                required property var modelData
                readonly property bool isCurrent: index === sourcesPane.current

                width: ListView.view.width
                height: 54
                color: isCurrent ? "#3a2a16" : "transparent"
                border.color: isCurrent ? page.theme.accent : "transparent"
                border.width: 2

                // Expand / collapse arrow
                Item {
                    id: arrow
                    x: 6 + source.modelData.depth * 28
                    width: 48
                    height: parent.height
                    Text {
                        anchors.centerIn: parent
                        visible: source.modelData.hasChildren
                        text: source.modelData.expanded ? "\u25BE" : "\u25B8"
                        color: page.theme.dim
                        font.pixelSize: 26
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: source.modelData.hasChildren
                        onClicked: page.mirror.toggleSource(source.index)
                    }
                }
                Text {
                    anchors {
                        left: arrow.right
                        right: parent.right
                        rightMargin: 12
                        verticalCenter: parent.verticalCenter
                    }
                    elide: Text.ElideRight
                    text: source.modelData.label
                    color: source.isCurrent || source.modelData.depth === 0 ? page.theme.text : "#c8ccd4"
                    font.pixelSize: source.modelData.depth === 0 ? 24 : 21
                    font.bold: source.modelData.depth === 0 || source.isCurrent
                }
                MouseArea {
                    anchors {
                        left: arrow.right
                        right: parent.right
                        top: parent.top
                        bottom: parent.bottom
                    }
                    onClicked: {
                        page.mirror.activateSource(source.index);
                        // A list picked by touch: back to the tracks. Folders
                        // (the Crates and Playlists headings) keep the pane open.
                        if (!source.modelData.hasChildren) {
                            page.sourcesByTouch = false;
                        }
                    }
                }
            }
        }
    }

    // --- Selected track and LOAD buttons ----------------------------------------
    Rectangle {
        id: side
        anchors {
            right: parent.right
            top: parent.top
            bottom: parent.bottom
        }
        width: 300
        radius: 6
        color: page.theme.panel

        readonly property bool hasSelection: page.mirror !== null && page.selectedRow >= 0
                && page.selectedRow < list.count

        Rectangle {
            id: sourcesButton
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                margins: 14
            }
            height: 52
            radius: 8
            color: sourcesArea.pressed ? page.theme.accent : (page.sourcesOpen ? page.theme.panelRaised : "transparent")
            border.color: page.sourcesOpen ? page.theme.accent : page.theme.faint
            border.width: 2
            Text {
                anchors.centerIn: parent
                text: page.sourcesOpen ? "TRACKS" : "SOURCES"
                color: sourcesArea.pressed ? "#101114" : page.theme.text
                font.pixelSize: 22
                font.bold: true
            }
            MouseArea {
                id: sourcesArea
                anchors.fill: parent
                // Closing a pane that Mixxx's focus opened only clears the
                // touch flag; it stays while the sidebar has focus.
                onClicked: page.sourcesByTouch = !page.sourcesOpen
            }
        }

        Column {
            anchors {
                left: parent.left
                right: parent.right
                top: sourcesButton.bottom
                margins: 14
            }
            spacing: 6
            Text {
                text: page.mirror && page.mirror.available
                        ? page.mirror.totalCount + " tracks"
                                + (page.mirror.totalCount > page.mirror.count
                                        ? " (first " + page.mirror.count + ")" : "")
                        : ""
                color: page.theme.dim
                font.pixelSize: 18
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                maximumLineCount: 3
                elide: Text.ElideRight
                text: side.hasSelection ? page.mirror.selectedTitle : "Tap a track"
                color: page.theme.text
                font.pixelSize: 24
                font.bold: true
            }
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: side.hasSelection ? page.mirror.selectedArtist : ""
                color: page.theme.dim
                font.pixelSize: 19
            }
        }

        // LOAD buttons laid out like the unit: left side 1/3, right side 2/4.
        Grid {
            anchors {
                left: parent.left
                right: parent.right
                bottom: parent.bottom
                margins: 14
            }
            columns: 2
            spacing: 12
            Repeater {
                model: [1, 2, 3, 4]
                delegate: Rectangle {
                    id: loadButton
                    required property int modelData
                    readonly property int deck: modelData
                    readonly property bool controlled: deck === page.leftDeck || deck === page.rightDeck
                    width: (side.width - 28 - 12) / 2
                    height: 96
                    radius: 8
                    opacity: side.hasSelection ? 1.0 : 0.4
                    color: loadArea.pressed ? page.theme.deckColor(deck) : page.theme.panelRaised
                    border.color: page.theme.deckColor(deck)
                    border.width: controlled ? 4 : 2
                    Column {
                        anchors.centerIn: parent
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: "LOAD"
                            color: loadArea.pressed ? "#101114" : page.theme.dim
                            font.pixelSize: 16
                            font.bold: true
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: loadButton.deck
                            color: loadArea.pressed ? "#101114" : page.theme.text
                            font.pixelSize: 40
                            font.bold: true
                        }
                    }
                    MouseArea {
                        id: loadArea
                        anchors.fill: parent
                        enabled: side.hasSelection
                        onClicked: page.mirror.loadRowToDeck(page.selectedRow, loadButton.deck)
                    }
                }
            }
        }
    }
}
// End of AI-generated text.
