// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QRectF>
#include <QSizeF>

class QPainter;

namespace mu::appshell {
// The game's first-launch Welcome card: a navy ground with clef watermarks running off its edges.
// An empty rectangle leaves that clef out. The welcome dialogs draw the same card in LaunchCard.qml.
void drawLaunchCard(QPainter* painter, const QSizeF& size, qreal radius, const QRectF& trebleClef, const QRectF& bassClef = QRectF());
}
