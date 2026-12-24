import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Window

Window {
    id: win
    objectName: "mainWindow"
    width: 1220
    height: 800
    minimumWidth: 1060
    minimumHeight: 680
    visible: true
    color: theme.background
    title: "huruverb — algorithmic reverb"
    property var eqModelRef: eq
    readonly property var decayShapeNames: ["bell", "lo shelf", "hi shelf", "notch"]
    readonly property var postShapeNames: ["bell", "lo shelf", "hi shelf", "lo cut", "hi cut"]

    function fmtDb(v) { return (v <= -119.5 ? "−∞" : v.toFixed(1)) + " dB" }
    function freqLabel(f) {
        return f >= 1000 ? (f / 1000).toFixed(f >= 10000 ? 1 : 2) + "k" : f.toFixed(0)
    }

    Rectangle {
        anchors.fill: parent
        color: theme.background
        radius: theme.radius

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 6

            // ---------------- header ----------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                color: theme.darkBackground
                radius: 4
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10

                    Text {
                        text: "HURUVERB"
                        font.family: theme.pixelFontFamily
                        font.pixelSize: 22
                        font.bold: true
                        color: theme.brightForeground
                    }
                    Text {
                        text: "reverb · " + eq.roomName
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.muted
                    }

                    Item { Layout.fillWidth: true }

                    // preset selector
                    Rectangle {
                        width: 26; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "◀"; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.stepPreset(-1) }
                    }
                    Rectangle {
                        objectName: "presetName"
                        width: 116; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text {
                            anchors.centerIn: parent
                            text: eq.presetName !== "" ? eq.presetName : "custom"
                            font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: presetPopup.visible = !presetPopup.visible }
                    }
                    Rectangle {
                        width: 26; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "▶"; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.stepPreset(1) }
                    }

                    // undo / redo / reset
                    Rectangle {
                        width: 30; height: 26; radius: 3
                        color: theme.lighterBackground
                        opacity: eq.canUndo ? 1 : 0.35
                        Text { anchors.centerIn: parent; text: "↶"; font.pixelSize: 14; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.undo() }
                    }
                    Rectangle {
                        width: 30; height: 26; radius: 3
                        color: theme.lighterBackground
                        opacity: eq.canRedo ? 1 : 0.35
                        Text { anchors.centerIn: parent; text: "↷"; font.pixelSize: 14; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.redo() }
                    }
                    Rectangle {
                        width: 62; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "reset"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.reset() }
                    }

                    // style buttons
                    Repeater {
                        model: ["modern", "vintage", "plate"]
                        delegate: Rectangle {
                            width: 62; height: 26; radius: 3
                            color: eq.style === index ? theme.accent : theme.lighterBackground
                            Text {
                                anchors.centerIn: parent; text: modelData
                                font.family: theme.fontFamily; font.pixelSize: 11
                                color: eq.style === index ? theme.darkBackground : theme.foreground
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.setStyle(index) }
                        }
                    }

                    // freeze
                    Rectangle {
                        objectName: "freezeButton"
                        width: 72; height: 26; radius: 3
                        color: eq.freeze ? theme.yellow : theme.lighterBackground
                        Text {
                            anchors.centerIn: parent; text: eq.freeze ? "freeze ●" : "freeze"
                            font.family: theme.fontFamily; font.pixelSize: 11
                            color: eq.freeze ? theme.darkBackground : theme.foreground
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.setFreeze(!eq.freeze) }
                    }
                }
            }

            // ---------------- canvas ----------------
            VerbCanvas {
                id: canvas
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 240
                eqModel: eq
            }

            // ---------------- band strip ----------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 104
                color: theme.darkBackground
                radius: 4

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 4

                    // decay bands row
                    RowLayout {
                        spacing: 6
                        Text { text: "DECAY RATE EQ"; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.accent; Layout.preferredWidth: 92 }
                        Rectangle {
                            objectName: "decayAdd"
                            width: 94; height: 22; radius: 3
                            color: theme.lighterBackground
                            Text { anchors.centerIn: parent; text: "+ decay band"; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: { const s = eq.addBand("decay", canvas.freqForX(canvas.width * 0.5), 3.0); if (s >= 0) { canvas.selKind = 0; canvas.selIndex = s } } }
                        }
                        Repeater {
                            model: eq.decayBands
                            delegate: Rectangle {
                                width: label.implicitWidth + 16; height: 22; radius: 3
                                color: (canvas.selKind === 0 && canvas.selIndex === modelData.index) ? theme.accent : theme.lighterBackground
                                Text {
                                    id: label; anchors.centerIn: parent
                                    text: win.freqLabel(modelData.freq) + " " + (modelData.gain >= 0 ? "+" : "") + modelData.gain.toFixed(1)
                                    font.family: theme.fontFamily; font.pixelSize: 10
                                    color: (canvas.selKind === 0 && canvas.selIndex === modelData.index) ? theme.darkBackground : theme.foreground
                                }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: { canvas.selKind = 0; canvas.selIndex = modelData.index } }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    // post bands row
                    RowLayout {
                        spacing: 6
                        Text { text: "POST EQ"; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.yellow; Layout.preferredWidth: 92 }
                        Rectangle {
                            objectName: "postAdd"
                            width: 88; height: 22; radius: 3
                            color: theme.lighterBackground
                            Text { anchors.centerIn: parent; text: "+ post band"; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: { const s = eq.addBand("post", canvas.freqForX(canvas.width * 0.5), -3.0); if (s >= 0) { canvas.selKind = 1; canvas.selIndex = s } } }
                        }
                        Repeater {
                            model: eq.postBands
                            delegate: Rectangle {
                                width: plabel.implicitWidth + 16; height: 22; radius: 3
                                color: (canvas.selKind === 1 && canvas.selIndex === modelData.index) ? theme.yellow : theme.lighterBackground
                                Text {
                                    id: plabel; anchors.centerIn: parent
                                    text: win.freqLabel(modelData.freq) + " " + (modelData.gain >= 0 ? "+" : "") + modelData.gain.toFixed(1)
                                    font.family: theme.fontFamily; font.pixelSize: 10
                                    color: (canvas.selKind === 1 && canvas.selIndex === modelData.index) ? theme.darkBackground : theme.foreground
                                }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: { canvas.selKind = 1; canvas.selIndex = modelData.index } }
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    // selected band editor
                    RowLayout {
                        spacing: 6
                        visible: win.selBand !== null
                        Text { text: (canvas.selKind === 0 ? "band " : "post ") + (win.selBand ? win.selBand.index + 1 : "")
                               font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted; Layout.preferredWidth: 92 }
                        Repeater {
                            model: canvas.selKind === 0 ? win.decayShapeNames : win.postShapeNames
                            delegate: Rectangle {
                                width: sText.implicitWidth + 12; height: 22; radius: 3
                                color: (win.selBand && win.selBand.shape === index) ? theme.lighterBackground : theme.darkBackground
                                border.width: 1; border.color: theme.lighterBackground
                                Text { id: sText; anchors.centerIn: parent; text: modelData; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.foreground }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: if (win.selBand) eq.setBand(canvas.selKind === 0 ? "decay" : "post", win.selBand.index, "shape", index) }
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Rectangle {
                            objectName: "bandRemove"
                            width: 66; height: 22; radius: 3
                            color: theme.lighterBackground
                            Text { anchors.centerIn: parent; text: "remove"; font.family: theme.fontFamily; font.pixelSize: 10; color: theme.red }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: if (win.selBand) { eq.removeBand(canvas.selKind === 0 ? "decay" : "post", win.selBand.index); if (eq.decayBands.length + eq.postBands.length === 0) canvas.selIndex = 0 } }
                        }
                    }
                }
            }

            // band parameter knobs for the selected band
            RowLayout {
                spacing: 8
                visible: win.selBand !== null
                Knob {
                    objectName: "bandFreqKnob"
                    label: "freq"; unit: "Hz"; logScale: true; from: 20; to: 18000; decimals: 1
                    value: win.selBand ? win.selBand.freq : 1000
                    onEdited: function(v) { eq.setBand(canvas.selKind === 0 ? "decay" : "post", win.selBand.index, "freq", v) }
                }
                Knob {
                    objectName: "bandGainKnob"
                    label: "gain"; unit: "dB"; from: canvas.selKind === 0 ? -18 : -24; to: canvas.selKind === 0 ? 18 : 24; decimals: 1
                    value: win.selBand ? win.selBand.gain : 0
                    onEdited: function(v) { eq.setBand(canvas.selKind === 0 ? "decay" : "post", win.selBand.index, "gain", v) }
                }
                Knob {
                    label: "Q"; from: 0.3; to: 12; logScale: true; decimals: 2
                    value: win.selBand ? win.selBand.q : 1
                    onEdited: function(v) { eq.setBand(canvas.selKind === 0 ? "decay" : "post", win.selBand.index, "q", v) }
                }
                Item { Layout.fillWidth: true }
            }

            // ---------------- main knobs ----------------
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 106
                spacing: 0
                Knob {
                    objectName: "spaceKnob"
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Space · " + eq.roomName; from: 0; to: 1; decimals: 2
                    value: eq.space
                    onEdited: function(v) { eq.setParam("space", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Decay Rate"; unit: "%"; from: 25; to: 400; decimals: 0
                    value: eq.decayRate * 100
                    onEdited: function(v) { eq.setParam("decayRate", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Predelay"; unit: "ms"; from: 0; to: 500; decimals: 1
                    value: eq.predelay
                    onEdited: function(v) { eq.setParam("predelay", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Character"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: eq.character * 100
                    onEdited: function(v) { eq.setParam("character", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Thickness"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: eq.thickness * 100
                    onEdited: function(v) { eq.setParam("thickness", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Distance"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: eq.distance * 100
                    onEdited: function(v) { eq.setParam("distance", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Brightness"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: eq.brightness * 100
                    onEdited: function(v) { eq.setParam("brightness", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Width"; unit: "%"; from: 0; to: 200; decimals: 0
                    value: eq.width * 100
                    onEdited: function(v) { eq.setParam("width", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Ducking"; unit: "dB"; from: 0; to: 24; decimals: 1
                    value: eq.ducking
                    onEdited: function(v) { eq.setParam("ducking", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Gate hold"; unit: "ms"; from: 0; to: 500; decimals: 0
                    value: eq.gateHold
                    onEdited: function(v) { eq.setParam("gateHold", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Mix"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: eq.mix * 100
                    onEdited: function(v) { eq.setParam("mix", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "In"; unit: "dB"; from: -24; to: 24; decimals: 1
                    value: eq.inputDb
                    onEdited: function(v) { eq.setParam("input", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Out"; unit: "dB"; from: -24; to: 24; decimals: 1
                    value: eq.outputDb
                    onEdited: function(v) { eq.setParam("output", v) }
                }
            }

            // gate toggle row + footer
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: theme.darkerBackground
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 32
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        spacing: 8
                        Text { text: "in"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.muted }
                        ComboBox {
                            id: inputPicker
                            objectName: "inputPicker"
                            enabled: !eq.racked
                            opacity: eq.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 250
                            model: eq.inputLabels
                            // The widget writes currentIndex itself on
                            // activation, which kills a plain `currentIndex:`
                            // binding — then a failed switch (or a change made
                            // from the CLI) could never be reflected back. A
                            // Binding object survives that write, so the picker
                            // keeps tracking the model.
                            Binding {
                                target: inputPicker
                                property: "currentIndex"
                                value: eq.inputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: eq.setInputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 12
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: inputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: inputPicker.height; width: inputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: inputPicker.delegateModel; currentIndex: inputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Text { text: "out"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.muted }
                        ComboBox {
                            id: outputPicker
                            objectName: "outputPicker"
                            enabled: !eq.racked
                            opacity: eq.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 250
                            model: eq.outputLabels
                            Binding {
                                target: outputPicker
                                property: "currentIndex"
                                value: eq.outputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: eq.setOutputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 12
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: outputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: outputPicker.height; width: outputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: outputPicker.delegateModel; currentIndex: outputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Rectangle {
                            objectName: "devicesRefresh"
                            enabled: !eq.racked
                            opacity: eq.racked ? 0.45 : 1.0
                            width: 74; height: 24; radius: 3
                            color: theme.lighterBackground
                            Text { anchors.centerIn: parent; text: "refresh"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.refreshDevices() }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 28
                        Layout.leftMargin: 12; Layout.rightMargin: 12
                        spacing: 14
                    Rectangle {
                        id: gateButton
                        objectName: "gateButton"
                        width: 84; height: 22; radius: 3
                        color: eq.gateOn ? theme.accent : theme.lighterBackground
                        Text { anchors.centerIn: parent; text: eq.gateOn ? "auto gate: on" : "auto gate: off"
                               font.family: theme.fontFamily; font.pixelSize: 10
                               color: eq.gateOn ? theme.darkBackground : theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.setGateOn(!eq.gateOn) }
                    }
                    Rectangle {
                        id: chainButton
                        objectName: "chainButton"
                        width: 98; height: 22; radius: 3
                        color: eq.chainOn ? theme.accent : theme.lighterBackground
                        opacity: eq.chainBusy ? 0.6 : 1
                        Text { anchors.centerIn: parent
                               text: "chain: " + (eq.chainBusy ? "…" : (eq.chainOn ? "on" : "off"))
                               font.family: theme.fontFamily; font.pixelSize: 10
                               color: eq.chainOn ? theme.darkBackground : theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: eq.toggleChain() }
                    }
                    Text {
                        visible: eq.racked
                        objectName: "rackHint"
                        text: "slot " + (eq.rackSlot + 1) + " — in/out follow the chain (routing is set in hururack)"
                        font.family: theme.fontFamily; font.pixelSize: 10
                        color: theme.yellow
                    }
                    Rectangle {
                        id: bypassButton
                        objectName: "bypassButton"
                        visible: eq.chainOn
                        width: 104; height: 22; radius: 3
                        color: eq.chainBypassed ? theme.yellow : theme.lighterBackground
                        opacity: eq.chainBusy ? 0.6 : 1
                        Text { anchors.centerIn: parent
                               text: "bypass: " + (eq.chainBypassed ? "on" : "off")
                               font.family: theme.fontFamily; font.pixelSize: 11
                               color: eq.chainBypassed ? theme.darkBackground : theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                            onClicked: eq.toggleChainBypass() }
                    }

                    Text {
                        text: eq.pluginRunning ? "● chain live" : "○ chain idle"
                        font.family: theme.fontFamily; font.pixelSize: 10
                        color: eq.pluginRunning ? theme.green : theme.muted
                    }
                    Text {
                        text: "in " + win.fmtDb(eq.levelIn) + "   out " + win.fmtDb(eq.levelOut)
                        font.family: "monospace"; font.pixelSize: 10; color: theme.foreground
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        id: statusText
                        objectName: "statusText"
                        text: eq.status !== "" ? eq.status : "drag a dot: freq/gain · wheel: Q · + band to add · double-click remove"
                        elide: Text.ElideRight
                        font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted
                        Layout.maximumWidth: 520
                    }
                    }
                }
            }
        }

        // ---------------- preset popup ----------------
        Rectangle {
            id: presetPopup
            objectName: "presetPopup"
            visible: false
            x: 8; y: 50
            width: 190
            height: Math.min(360, 12 + eq.presets.length * 24)
            color: theme.darkBackground
            border.color: theme.lighterBackground
            border.width: 1
            radius: 4
            z: 20
            ListView {
                anchors.fill: parent; anchors.margins: 6
                model: eq.presets
                spacing: 2
                delegate: Rectangle {
                    width: ListView.view.width; height: 24; radius: 2
                    color: eq.presetName === modelData ? theme.accent : "transparent"
                    Text {
                        anchors.verticalCenter: parent.verticalCenter; x: 8
                        text: modelData
                        font.family: theme.fontFamily; font.pixelSize: 11
                        color: eq.presetName === modelData ? theme.darkBackground : theme.foreground
                    }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                        onClicked: { eq.loadPreset(modelData); presetPopup.visible = false } }
                }
            }
        }
    }

    property var selKind: canvas.selKind
    property var selBand: {
        const list = selKind === 0 ? eq.decayBands : eq.postBands
        for (let i = 0; i < list.length; ++i)
            if (list[i].index === canvas.selIndex) return list[i]
        return list.length > 0 ? list[0] : null
    }

    function stepPreset(dir) {
        const ps = eq.presets
        if (ps.length === 0) return
        let i = ps.indexOf(eq.presetName)
        i = (i < 0 ? 0 : i + dir + ps.length) % ps.length
        eq.loadPreset(ps[i])
    }
}
