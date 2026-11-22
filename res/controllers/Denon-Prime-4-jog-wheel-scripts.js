// eslint-disable-next-line no-var
var Prime4Jog = {};

// Drives one of the Prime 4's two jog wheel displays. Each display is its own
// MIDI device, so Mixxx runs one copy of this script per wheel. The protocol
// follows Engine OS's own JC11_Display_Device.qml / JC11_Display_Assignments.qml:
// the display draws its graphics itself, and the host only switches elements
// on and off, sets their colours and sends the platter angle.

// Deck colours, matching deckColors in Denon-Prime-4-scripts.js
const jogDeckColours = {
    1: [0x00, 0xFF, 0x00], // green
    2: [0x00, 0x00, 0xFF], // blue
    3: [0xFF, 0x00, 0x00], // red
    4: [0xFF, 0xFF, 0x00], // yellow
};

// Display brightness, 0-127 (Engine OS's "High" setting is 105)
const jogBrightness = 105;

// Display elements (setElementColour) and their enable bits (updateElements)
const element = {
    artwork: 0,
    logo: 1,
    platterRing: 2,
    platterIndicator: 3,
    slipRing: 4,
    slipIndicator: 5,
    loopText: 8,
    jumpIcon: 10,
    loopIcon: 11,
};

// Glyphs the display can show as loop / beat jump / layer text
const glyphs = {
    "1/64": 0x00, "1/32": 0x01, "1/16": 0x02, "1/8": 0x03, "1/4": 0x04, "1/2": 0x05,
    "1": 0x06, "2": 0x07, "3": 0x10, "4": 0x08, "6": 0x11, "8": 0x09, "9": 0x12,
    "16": 0x0A, "32": 0x0B, "64": 0x0C, "A": 0x0E, "B": 0x0F, "--": 0x0D,
};
const beatsToGlyph = function(beats) {
    const text = beats >= 1 ? String(Math.round(beats)) : `1/${Math.round(1 / beats)}`;
    return text in glyphs ? glyphs[text] : glyphs["--"];
};

// One turn of the platter is 1.8 s of track time (33 1/3 rpm), as in Engine OS
const secondsPerTurn = 60 / (33 + 1 / 3);

// How Denon-Prime-4-scripts.js tells this script which deck a wheel controls:
// it writes 0 to this push button of the deck. Push buttons pass on every
// write, even an unchanged value, and this one only acts on a press (> 0),
// so the write does nothing else.
const layerSignalKey = "waveform_zoom_set_default";

let display; // SysEx device id: 0x10 left, 0x30 right
let wheelDecks = []; // the two Mixxx decks this wheel can control
let activeDeck;
let ready = false; // the display has finished decoding its built-in images
let lastAngle = -1;
let lastElements = "";
let transient = null; // {glyph, icon} shown briefly after a change
let transientTimer = 0;
let readyTimer = 0;
let positionTimer = 0;
const connections = [];

// Simplify process of sending SysEx messages
const sysex = function(sysExMsg) {
    midi.sendSysexMsg(sysExMsg, sysExMsg.length);
};

// Send a command to this display: F0 00 02 0B <id> 08 <cmd> 00 <len> <data> F7
const displayCommand = function(command, data) {
    sysex([0xF0, 0x00, 0x02, 0x0B, display, 0x08, command, 0x00, data.length, ...data, 0xF7]);
};

// Determine which display to send SysEx messages to. The port name is
// "PRIME 4 Left Wheel Display ..." or "PRIME 4 Right Wheel Display ...", but
// the OS may add a prefix or suffix, so search for the side instead of
// relying on its position.
const wheelSideToSysex = function(id) {
    if (/\bLeft\b/i.test(id)) {
        return 0x10;
    }
    if (/\bRight\b/i.test(id)) {
        return 0x30;
    }
    console.warn(`Could not tell which jog wheel display this is: ${id}`);
    return undefined;
};

// Colours go as ARGB with each byte split into two nibbles
const setElementColour = function(id, rgb, alpha) {
    const bytes = [Math.round((alpha === undefined ? 1 : alpha) * 255), ...rgb];
    const nibbles = [];
    for (const b of bytes) {
        nibbles.push((b >> 4) & 0x0F, b & 0x0F);
    }
    displayCommand(0x0B, [id, ...nibbles]);
};

const setBrightness = function(value) {
    displayCommand(0x7C, [value]);
};

const group = deck => `[Channel${deck}]`;

const applyColours = function() {
    const colour = jogDeckColours[activeDeck];
    setElementColour(element.artwork, [0xFF, 0xFF, 0xFF], 0.85);
    setElementColour(element.logo, [0xFF, 0xFF, 0xFF]);
    setElementColour(element.platterRing, colour);
    setElementColour(element.platterIndicator, [0xFF, 0xFF, 0xFF]);
    setElementColour(element.loopText, [0xFF, 0xFF, 0xFF]);
    setElementColour(element.jumpIcon, [0xFF, 0xFF, 0xFF]);
    setElementColour(element.loopIcon, [0xFF, 0xFF, 0xFF]);
};

// ---- Album art ----
// Format decoded from Engine OS (ImagePainter::imageToByteArrays): a 198x198
// PNG, rotated 180° with black outside the platter circle, sent as a start
// packet (total size), data packets of 3,500 PNG bytes packed into 7-bit
// bytes, and an end packet (slot + sum of all PNG bytes). The display acks
// each packet (command 0x0F) and reports 0x10 once it has decoded the image.
// Getting the cover art needs engine.getCoverArtPng(), which stock Mixxx does
// not have; without it the display keeps showing the logo.
const artworkSize = 198;
const artworkChunk = 3500;
const artworkMaxPng = 0x40000;

// Each wheel layer has its own artwork slot on the display, as in Engine OS:
// slot 1 for decks 1/2, slot 2 for decks 3/4
const artworkSlot = deck => wheelDecks.indexOf(deck) + 1;
const artworkReady = {}; // deck -> its art is on the display

let upload = null; // {deck, packets, next, timer}
const uploadQueue = [];
const artworkTimers = {};

const sevenBitBytes = (value, count) => {
    const bytes = [];
    for (let i = count - 1; i >= 0; i--) {
        bytes.push((value >> (7 * i)) & 0x7F);
    }
    return bytes;
};

// MSB-first 8-to-7-bit packing, restarted for every packet
const pack7 = function(data) {
    const out = [];
    let carry = 0;
    let k = 0;
    for (const b of data) {
        out.push(carry | (b >> (k + 1)));
        carry = (b << (6 - k)) & 0x7F;
        k++;
        if (k === 7) {
            out.push(carry);
            carry = 0;
            k = 0;
        }
    }
    if (k) {
        out.push(carry);
    }
    return out;
};

const artworkPackets = function(png, slot) {
    const head = [0xF0, 0x00, 0x02, 0x0B, display, 0x08];
    const packets = [[...head, 0x0C, 0x00, 0x03, ...sevenBitBytes(png.length, 3), 0xF7]];
    let checksum = 0;
    for (let offset = 0; offset < png.length; offset += artworkChunk) {
        const chunk = png.subarray(offset, offset + artworkChunk);
        for (const b of chunk) {
            checksum = (checksum + b) >>> 0;
        }
        const data = pack7(chunk);
        packets.push([...head, 0x0D, ...sevenBitBytes(data.length + 3, 2),
            ...sevenBitBytes(offset, 3), ...data, 0xF7]);
    }
    const nibbles = [];
    for (let shift = 28; shift >= 0; shift -= 4) {
        nibbles.push((checksum >>> shift) & 0x0F);
    }
    packets.push([...head, 0x0E, 0x00, 0x09, slot, ...nibbles, 0xF7]);
    return packets;
};

// Switch display elements on and off for the active deck's state
const updateElements = function() {
    if (!ready) {
        return;
    }
    const g = group(activeDeck);
    const loaded = engine.getValue(g, "track_loaded") > 0;
    const looping = loaded && engine.getValue(g, "loop_enabled") > 0;
    const text = transient || (looping ? {glyph: beatsToGlyph(engine.getValue(g, "beatloop_size")), icon: "loop"} : null);

    // Element Enable/Disable 1: bit 0 artwork, 1 logo, 2 platter ring,
    // 4 slip ring, 5 slip indicator. Like Engine OS, keep the artwork layer
    // on: the deck's own slot once its album art is on the display, otherwise
    // slot 0 (the built-in image). The logo and platter ring are drawn on it.
    const first = 1 << 0 | (loaded ? 1 << 2 : 1 << 1);
    const slot = loaded && artworkReady[activeDeck] ? artworkSlot(activeDeck) : 0;
    // Element Enable/Disable 2: bit 1 loop/layer text, 3 jump icon, 4 loop icon
    let second = 0;
    if (text) {
        second |= 1 << 1;
        if (text.icon === "jump") {
            second |= 1 << 3;
        } else if (text.icon === "loop") {
            second |= 1 << 4;
        }
    }
    const data = [first, second, slot, text ? text.glyph : glyphs["--"]];
    const key = data.join(",");
    if (key !== lastElements) {
        lastElements = key;
        displayCommand(0x0A, data);
    }
};

// Show a glyph (and icon) for a second, as Engine OS does after a change
const showBriefly = function(glyph, icon) {
    transient = {glyph: glyph, icon: icon};
    if (transientTimer) {
        engine.stopTimer(transientTimer);
    }
    transientTimer = engine.beginTimer(1000, () => {
        transientTimer = 0;
        transient = null;
        updateElements();
    }, true);
    updateElements();
};

// Runs one artwork upload at a time. finish, sendNext and startNext call
// each other, so they live on one object rather than as separate constants.
const uploader = {
    finish(success) {
        if (!upload) {
            return;
        }
        if (upload.timer) {
            engine.stopTimer(upload.timer);
        }
        if (success && !upload.stale) {
            artworkReady[upload.deck] = true;
        }
        upload = null;
        updateElements();
        uploader.startNext();
    },
    // Send the next packet of the running upload; the display's ack sends the one after
    sendNext() {
        if (upload.timer) {
            engine.stopTimer(upload.timer);
        }
        sysex(upload.packets[upload.next]);
        upload.next++;
        // Give up if the display stops answering (Engine OS waits 3 s)
        upload.timer = engine.beginTimer(3000, () => {
            upload.timer = 0;
            console.warn(`Jog display ${display.toString(16)}: artwork upload timed out`);
            uploader.finish(false);
        }, true);
    },
    startNext() {
        if (upload || !uploadQueue.length) {
            return;
        }
        upload = uploadQueue.shift();
        upload.next = 0;
        upload.timer = 0;
        uploader.sendNext();
    },
};

// Fetch the deck's cover art and queue it for the display
const loadArtwork = function(deck) {
    artworkReady[deck] = false;
    if (upload && upload.deck === deck) {
        upload.stale = true; // the deck has a new track; don't show the old art
    }
    for (let i = uploadQueue.length - 1; i >= 0; i--) {
        if (uploadQueue[i].deck === deck) {
            uploadQueue.splice(i, 1);
        }
    }
    updateElements();
    if (typeof engine.getCoverArtPng !== "function" || !engine.getValue(group(deck), "track_loaded")) {
        return;
    }
    const png = new Uint8Array(engine.getCoverArtPng(group(deck), artworkSize, 180, true));
    if (!png.length || png.length > artworkMaxPng) {
        return;
    }
    uploadQueue.push({deck: deck, packets: artworkPackets(png, artworkSlot(deck))});
    uploader.startNext();
};

// Mixxx updates the track info shortly after track_loaded, so wait a moment
const scheduleArtwork = function(deck) {
    if (artworkTimers[deck]) {
        engine.stopTimer(artworkTimers[deck]);
    }
    artworkTimers[deck] = engine.beginTimer(300, () => {
        artworkTimers[deck] = 0;
        loadArtwork(deck);
    }, true);
};

// Each wheel can control two decks (1/3 or 2/4). This script runs separately
// from the main mapping, so the main mapping announces which deck a wheel
// now controls by writing 0 to that deck's waveform_zoom_set_default (see
// layerSignalKey); touching or nudging a wheel also selects its deck.
const setActiveDeck = function(deck) {
    if (deck === activeDeck) {
        return;
    }
    activeDeck = deck;
    lastAngle = -1;
    if (ready) {
        applyColours();
        showBriefly(glyphs[String(deck)]);
    }
};

// The platter indicator follows the track position, as a pitch bend value
// on MIDI channel 1 giving the angle within one turn
const sendPlatterAngle = function() {
    if (!ready) {
        return;
    }
    const g = group(activeDeck);
    const samples = engine.getValue(g, "track_samples");
    const sampleRate = engine.getValue(g, "track_samplerate");
    if (!(samples > 0 && sampleRate > 0)) {
        return;
    }
    const seconds = engine.getValue(g, "playposition") * samples / (sampleRate * 2);
    const turn = script.posMod(seconds, secondsPerTurn) / secondsPerTurn;
    const angle = Math.min(0x3FFF, Math.round(turn * 0x3FFF));
    if (angle !== lastAngle) {
        lastAngle = angle;
        midi.sendShortMsg(0xE0, angle & 0x7F, (angle >> 7) & 0x7F);
    }
};

const startDisplay = function() {
    if (ready) {
        return;
    }
    ready = true;
    if (readyTimer) {
        engine.stopTimer(readyTimer);
        readyTimer = 0;
    }
    setBrightness(jogBrightness);
    applyColours();
    lastElements = "";
    updateElements();
    for (const deck of wheelDecks) {
        scheduleArtwork(deck);
    }
};

Prime4Jog.init = function(id, _debug) {
    display = wheelSideToSysex(id);
    if (display === undefined) {
        return;
    }
    wheelDecks = display === 0x10 ? [1, 3] : [2, 4];
    activeDeck = wheelDecks[0];

    // Start decoding images; the display answers with command 0x10 when done
    displayCommand(0x10, []);
    // In case that answer never comes (Engine OS waits 17 s)
    readyTimer = engine.beginTimer(5000, () => {
        readyTimer = 0;
        startDisplay();
    }, true);

    for (const deck of wheelDecks) {
        const g = group(deck);
        connections.push(engine.makeConnection(g, "loop_enabled", () => {
            if (deck === activeDeck) {
                updateElements();
            }
        }));
        // A new track (or an eject): replace this deck's album art
        connections.push(engine.makeConnection(g, "track_loaded", () => {
            if (ready) {
                artworkReady[deck] = false;
                if (deck === activeDeck) {
                    updateElements();
                }
                scheduleArtwork(deck);
            }
        }));
        connections.push(engine.makeConnection(g, "beatloop_size", value => {
            if (deck === activeDeck) {
                showBriefly(beatsToGlyph(value), "loop");
            }
        }));
        connections.push(engine.makeConnection(g, "beatjump_size", value => {
            if (deck === activeDeck) {
                showBriefly(beatsToGlyph(Math.abs(value)), "jump");
            }
        }));
        // Touching or nudging this wheel moves the deck it controls
        for (const key of ["scratch2_enable", "jog"]) {
            connections.push(engine.makeConnection(g, key, value => {
                if (value) {
                    setActiveDeck(deck);
                }
            }));
        }
        // The main mapping switched this wheel to this deck
        connections.push(engine.makeConnection(g, layerSignalKey, () => setActiveDeck(deck)));
    }

    positionTimer = engine.beginTimer(20, sendPlatterAngle);
};

// SysEx from the display: command 0x10 means it has finished decoding its
// images and is ready for element updates
Prime4Jog.incomingData = function(data, _length) {
    if (!(data[0] === 0xF0 && data[1] === 0x00 && data[2] === 0x02 && data[3] === 0x0B)) {
        return;
    }
    const command = data[6];
    if (command === 0x10) {
        // Images decoded: at start-up the built-in ones, later our album art
        if (!ready) {
            startDisplay();
        } else {
            updateElements();
        }
    } else if (command === 0x0F && upload) {
        // Ack for an artwork packet; byte 9 is 0 for success
        if (data[9] !== 0x00) {
            console.warn(`Jog display ${display.toString(16)}: artwork upload failed (${data[9]})`);
            uploader.finish(false);
        } else if (upload.next < upload.packets.length) {
            uploader.sendNext();
        } else {
            uploader.finish(true);
        }
    }
};

Prime4Jog.shutdown = function() {
    if (display === undefined) {
        return;
    }
    for (const timer of [positionTimer, readyTimer, transientTimer, upload ? upload.timer : 0,
        ...Object.values(artworkTimers)]) {
        if (timer) {
            engine.stopTimer(timer);
        }
    }
    for (const connection of connections) {
        connection.disconnect();
    }
    setBrightness(127);
    displayCommand(0x0A, [0x00, 0x00, 0x00, 0x00]);
};
