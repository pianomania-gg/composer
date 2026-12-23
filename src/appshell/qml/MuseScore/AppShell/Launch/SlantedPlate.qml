// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick

// A rounded parallelogram with the game's 7° lean, centred on its item. It paints past the item's
// sides by the lean, and below it by the lip.
Item {
    id: root

    property real radius: 6
    property color topColor: "transparent"
    property color bottomColor: topColor
    property color edgeColor: "transparent"
    property real edgeWidth: 1
    property real lip: 0
    property color lipColor: "transparent"
    property bool ringed: false

    readonly property int bleed: 12

    onTopColorChanged: canvas.requestPaint()
    onBottomColorChanged: canvas.requestPaint()
    onEdgeColorChanged: canvas.requestPaint()
    onRingedChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        anchors.margins: -root.bleed
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        // Traces the plate grown by `grow` on every side and moved down by `drop`.
        function trace(ctx, grow, drop) {
            const h = root.height + grow * 2
            const lean = h / 2 * Math.tan(7 * Math.PI / 180)
            const left = root.bleed - grow
            const top = left + drop
            const right = root.bleed + root.width + grow
            const points = [[left + lean, top], [right + lean, top], [right - lean, top + h], [left - lean, top + h]]
            ctx.beginPath()
            // Begin midway down the left edge, to give arcTo an incoming tangent.
            ctx.moveTo((points[3][0] + points[0][0]) / 2, (points[3][1] + points[0][1]) / 2)
            for (let i = 0; i < 4; ++i) {
                const next = points[(i + 1) % 4]
                ctx.arcTo(points[i][0], points[i][1], next[0], next[1], root.radius + grow)
            }
            ctx.closePath()
        }

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            if (root.lip > 0) {
                trace(ctx, 0, root.lip)
                ctx.fillStyle = root.lipColor
                ctx.fill()
            }
            const face = ctx.createLinearGradient(0, root.bleed, 0, root.bleed + root.height)
            face.addColorStop(0, root.topColor)
            face.addColorStop(1, root.bottomColor)
            trace(ctx, 0, 0)
            ctx.fillStyle = face
            ctx.fill()
            trace(ctx, -root.edgeWidth / 2, 0)
            ctx.strokeStyle = root.edgeColor
            ctx.lineWidth = root.edgeWidth
            ctx.stroke()
            if (root.ringed) {
                trace(ctx, 4, 0)
                ctx.strokeStyle = "#afd3ff"
                ctx.lineWidth = 2
                ctx.stroke()
            }
        }
    }
}
