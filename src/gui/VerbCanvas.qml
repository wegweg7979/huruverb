import QtQuick

// The reverb display: live output spectrum (grey), the Decay Rate EQ curve
// (accent, ±18 dB) and the Post EQ curve (yellow, ±24 dB). Band dots can be
// dragged (frequency / gain), wheeled (Q), and clicked to select.
Item {
    id: canvas
    objectName: "verbCanvas"
    property var eqModel
    property int selKind: 0            // 0 = decay, 1 = post
    property int selIndex: 0
    property real dragFreq: 0
    property real dragGain: 0
    property bool dragging: false

    readonly property real fMin: 20.0
    readonly property real fMax: 20000.0
    readonly property real decRange: 18.0
    readonly property real postRange: 24.0
    readonly property real decMidY: height * 0.40
    readonly property real postMidY: height * 0.78
    readonly property real decScale: height * 0.28 / decRange
    readonly property real postScale: height * 0.18 / postRange

    function freqForX(x) { return fMin * Math.pow(fMax / fMin, Math.max(0, Math.min(1, x / width))) }
    function xForFreq(f) { return width * Math.log(Math.max(fMin, f) / fMin) / Math.log(fMax / fMin) }
    function yForDecay(db) { return decMidY - db * decScale }
    function dbForDecayY(y) { return (decMidY - y) / decScale }
    function yForPost(db) { return postMidY - db * postScale }
    function dbForPostY(y) { return (postMidY - y) / postScale }

    function bandAt(x, y) {
        let best = null, bestD = 15
        if (!eqModel) return null
        const db = eqModel.decayBands, pb = eqModel.postBands
        for (let i = 0; i < db.length; ++i) {
            const b = db[i]
            const bx = xForFreq(b.freq), by = yForDecay(b.gain)
            const d = Math.hypot(x - bx, y - by)
            if (d < bestD) { bestD = d; best = { kind: 0, index: b.index, freq: b.freq, gain: b.gain } }
        }
        for (let i = 0; i < pb.length; ++i) {
            const b = pb[i]
            const bx = xForFreq(b.freq), by = yForPost(b.gain)
            const d = Math.hypot(x - bx, y - by)
            if (d < bestD) { bestD = d; best = { kind: 1, index: b.index, freq: b.freq, gain: b.gain } }
        }
        return best
    }

    Canvas {
        id: paint
        anchors.fill: parent

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const w = width, h = height
            if (w < 20 || h < 20) return

            // background
            ctx.fillStyle = theme.darkBackground

            // log-frequency grid
            ctx.strokeStyle = theme.lighterBackground
            ctx.lineWidth = 1
            ctx.font = "10px monospace"
            ctx.fillStyle = theme.muted
            for (const f of [30, 60, 120, 250, 500, 1000, 2000, 4000, 8000, 16000]) {
                const x = xForFreq(f)
                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, h); ctx.stroke()
                ctx.fillText(f >= 1000 ? (f / 1000) + "k" : String(f), x + 3, h - 4)
            }
            // centre lines for the two curves
            ctx.setLineDash([3, 4])
            ctx.beginPath(); ctx.moveTo(0, decMidY); ctx.lineTo(w, decMidY); ctx.stroke()
            ctx.beginPath(); ctx.moveTo(0, postMidY); ctx.lineTo(w, postMidY); ctx.stroke()
            ctx.setLineDash([])

            // spectrum
            const sp = eqModel ? eqModel.spectrum : []
            if (sp.length > 0) {
                ctx.strokeStyle = theme.lighterBackground
                ctx.fillStyle = "rgba(120,130,160,0.35)"
                ctx.beginPath()
                for (let b = 0; b < sp.length; ++b) {
                    const f = fMin * Math.pow(fMax / fMin, b / (sp.length - 1))
                    const x = xForFreq(f)
                    const lvl = Math.max(-120, Math.min(0, sp[b]))
                    const y = h * (1.0 - (lvl + 120) / 120) * 0.92
                    if (b === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.lineTo(w, h); ctx.lineTo(0, h); ctx.closePath()
                ctx.fill()
            }

            // decay EQ curve
            const dc = eqModel ? eqModel.decayCurve : []
            if (dc.length > 1) {
                ctx.strokeStyle = theme.accent
                ctx.lineWidth = 2
                ctx.beginPath()
                for (let i = 0; i < dc.length; ++i) {
                    const x = w * i / (dc.length - 1)
                    const y = yForDecay(Math.max(-decRange, Math.min(decRange, dc[i])))
                    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }
            // post EQ curve
            const pc = eqModel ? eqModel.postCurve : []
            if (pc.length > 1) {
                ctx.strokeStyle = theme.yellow
                ctx.lineWidth = 2
                ctx.beginPath()
                for (let i = 0; i < pc.length; ++i) {
                    const x = w * i / (pc.length - 1)
                    const y = yForPost(Math.max(-postRange, Math.min(postRange, pc[i])))
                    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }

            // band dots
            if (eq) {
                const db = eqModel.decayBands, pb = eqModel.postBands
                for (let i = 0; i < db.length; ++i) {
                    const b = db[i]
                    const x = xForFreq(b.freq), y = yForDecay(b.gain)
                    const active = selKind === 0 && selIndex === b.index
                    ctx.fillStyle = active ? theme.brightForeground : theme.accent
                    ctx.beginPath(); ctx.arc(x, y, active ? 7 : 5, 0, Math.PI * 2); ctx.fill()
                    ctx.strokeStyle = theme.darkBackground; ctx.lineWidth = 1.5; ctx.stroke()
                }
                for (let i = 0; i < pb.length; ++i) {
                    const b = pb[i]
                    const x = xForFreq(b.freq), y = yForPost(b.gain)
                    const active = selKind === 1 && selIndex === b.index
                    ctx.fillStyle = active ? theme.brightForeground : theme.yellow
                    ctx.beginPath(); ctx.arc(x, y, active ? 7 : 5, 0, Math.PI * 2); ctx.fill()
                    ctx.strokeStyle = theme.darkBackground; ctx.lineWidth = 1.5; ctx.stroke()
                }
            }
        }

        Connections {
            target: eqModel
            function onChanged() { paint.requestPaint() }
            function onBandsChanged() { paint.requestPaint() }
            function onMetersChanged() { paint.requestPaint() }
        }
        Connections {
            target: canvas
            function onWidthChanged() { paint.requestPaint() }
            function onHeightChanged() { paint.requestPaint() }
            function onSelKindChanged() { paint.requestPaint() }
            function onSelIndexChanged() { paint.requestPaint() }
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: (canvas.bandAt(mouseX, mouseY) || canvas.dragging) ? Qt.PointingHandCursor : Qt.CrossCursor

        onPressed: function(mouse) {
            const hit = canvas.bandAt(mouse.x, mouse.y)
            if (hit) {
                canvas.selKind = hit.kind
                canvas.selIndex = hit.index
                canvas.dragging = true
            } else {
                canvas.dragging = false
            }
        }
        onPositionChanged: function(mouse) {
            if (!pressed || !canvas.dragging) return
            const f = Math.max(20, Math.min(18000, canvas.freqForX(mouse.x)))
            const g = canvas.selKind === 0
                ? Math.max(-18, Math.min(18, canvas.dbForDecayY(mouse.y)))
                : Math.max(-24, Math.min(24, canvas.dbForPostY(mouse.y)))
            if (canvas.selKind === 0) {
                eqModel.setBand("decay", canvas.selIndex, "freq", f)
                eqModel.setBand("decay", canvas.selIndex, "gain", g)
            } else {
                eqModel.setBand("post", canvas.selIndex, "freq", f)
                eqModel.setBand("post", canvas.selIndex, "gain", g)
            }
        }
        onReleased: canvas.dragging = false

        onWheel: function(wheel) {
            const hit = canvas.bandAt(wheel.x, wheel.y)
            if (!hit) return
            const kind = hit.kind === 0 ? "decay" : "post"
            const b = hit.kind === 0
                ? eqModel.decayBands.find(x => x.index === hit.index)
                : eqModel.postBands.find(x => x.index === hit.index)
            if (!b) return
            const step = wheel.angleDelta.y > 0 ? 1.12 : 1 / 1.12
            const nq = Math.max(0.3, Math.min(12, b.q * step))
            eqModel.setBand(kind, hit.index, "q", nq)
        }
    }
}
