// AI-generated (Claude): colours and sizes for the PRIME 4 screen. One
// instance lives in the scene root and is handed to every component.
import QtQuick 2.15

QtObject {
    readonly property color background: "#101114"
    readonly property color panel: "#1c1e24"
    readonly property color panelRaised: "#262a33"
    readonly property color text: "#f2f2f2"
    readonly property color dim: "#8a8f99"
    readonly property color faint: "#4a4f59"
    readonly property color accent: "#ff7a00"
    // Decks on the left side of the unit (1, 3) and the right side (2, 4).
    readonly property color left: "#3c9be6"
    readonly property color right: "#ff7a00"
    readonly property color on: "#5fd35f"
    readonly property color warn: "#ff4d4d"
    readonly property string mono: "Consolas"

    function deckColor(deckNumber) {
        return deckNumber % 2 === 1 ? left : right;
    }
}
// End of AI-generated text.
