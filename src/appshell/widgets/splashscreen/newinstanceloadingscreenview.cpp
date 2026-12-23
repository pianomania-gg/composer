/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2022 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "newinstanceloadingscreenview.h"

#include <QPainter>

#include "launchcard.h"
#include "project/internal/composerdialogstyle.h"

#include "translation.h"

using namespace mu::appshell;

static constexpr qreal smallCardRadius = 10.0;
static constexpr QRectF smallCardTrebleClefRect(-6.0, -126.0, 94.0, 246.0);
static const QColor smallCardMessageColor("#eef1f5");

NewInstanceLoadingScreenView::NewInstanceLoadingScreenView(bool forNewScore, const QString& openingFileName, QWidget* parent)
    : QWidget(parent), muse::Contextable(muse::iocCtxForQWidget(this))
{
    setAttribute(Qt::WA_TranslucentBackground);

    if (forNewScore) {
        // When a new instance is being opened because a new score has to be created
        m_message = muse::qtrc("appshell", "Loading new score…\u200e");
        m_dialogSize = QSize(288, 80);
    } else if (!openingFileName.isEmpty()) {
        // When a new instance is being opened because a score has to be opened, of which the name is known
        m_message = muse::qtrc("appshell", "Loading “%1”…\u200e").arg(openingFileName);
        m_dialogSize = QSize(360, 80);
    } else {
        // When a new instance is being opened because a score has to be opened, of which the name is not known
        // This is the case when opening a score from the file manager or from MuseScore.com on non-macOS systems,
        // because then a new instance is launched by the OS, which doesn't tell MuseScore about the name of the score.
        m_message = muse::qtrc("appshell", "Loading score…\u200e");
        m_dialogSize = QSize(288, 80);
    }

    resize(m_dialogSize);
}

bool NewInstanceLoadingScreenView::event(QEvent* event)
{
    if (event->type() == QEvent::Paint) {
        QPainter painter(this);
        painter.setLayoutDirection(layoutDirection());
        draw(&painter);
    }

    return QWidget::event(event);
}

void NewInstanceLoadingScreenView::draw(QPainter* painter)
{
    painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

    drawLaunchCard(painter, m_dialogSize, smallCardRadius, smallCardTrebleClefRect);

    // Draw message
    QFont font(project::composer::dialogFonts().strong);
    font.setWeight(QFont::DemiBold);
    font.setPixelSize(15);

    painter->setFont(font);
    painter->setPen(smallCardMessageColor);

    QFontMetrics fontMetrics(font);
    QRectF messageRectangle(0, 0, m_dialogSize.width(), m_dialogSize.height());
    messageRectangle -= QMargins(8, 8, 8, 8);

    QString elidedText = fontMetrics.elidedText(m_message, Qt::ElideMiddle, messageRectangle.width());
    painter->drawText(messageRectangle, Qt::AlignCenter | Qt::TextDontClip, elidedText);
}
