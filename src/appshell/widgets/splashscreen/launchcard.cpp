// SPDX-License-Identifier: GPL-3.0-only
#include "launchcard.h"

#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>

static const QColor CARD_COLOR("#181f2f");
static const QColor CARD_EDGE_COLOR("#29344d");

static void drawClef(QPainter* painter, const QString& path, const QRectF& rect)
{
    if (!rect.isEmpty()) {
        QSvgRenderer(path).render(painter, rect);
    }
}

void mu::appshell::drawLaunchCard(QPainter* painter, const QSizeF& size, qreal radius, const QRectF& trebleClef, const QRectF& bassClef)
{
    const QRectF card(QPointF(0.0, 0.0), size);
    QPainterPath ground;
    ground.addRoundedRect(card, radius, radius);
    painter->fillPath(ground, CARD_COLOR);

    painter->save();
    painter->setClipPath(ground);
    drawClef(painter, ":/resources/welcome/treble-clef.svg", trebleClef);
    drawClef(painter, ":/resources/welcome/bass-clef.svg", bassClef);
    painter->restore();

    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(CARD_EDGE_COLOR, 1.0));
    painter->drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);
}
