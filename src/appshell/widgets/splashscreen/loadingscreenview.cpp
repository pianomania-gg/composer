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

#include "loadingscreenview.h"

#include <QPainter>

#include "launchcard.h"
#include "project/internal/composerdialogstyle.h"

#include "translation.h"

using namespace mu::appshell;

static constexpr QSize loadingScreenSize(800, 380);
static constexpr qreal cornerRadius = 12.0;
static constexpr QRectF trebleClefRect(-24.0, -325.0, 295.0, 773.0);
static constexpr QRectF bassClefRect(629.0, 77.0, 207.0, 269.0);

static constexpr QRectF wordmarkRect(185.0, 102.0, 430.0, 64.0);

static const QColor nameColor("#eef1f5");
static constexpr qreal nameBaseline = 229.0;

static const QString website("pianomania.gg");
static const QColor versionColor("#ebc67d");
static const QColor websiteColor("#a9b5c4");
static constexpr QRectF versionRect(30.0, 314.0, 740.0, 20.0);
static constexpr QRectF websiteRect(30.0, 334.0, 740.0, 20.0);

LoadingScreenView::LoadingScreenView(QWidget* parent)
    : QWidget(parent), muse::Contextable(muse::iocCtxForQWidget(this)),
    m_wordmark(":/resources/welcome/pianomania-wordmark.png")
{
    setAttribute(Qt::WA_TranslucentBackground);
    resize(loadingScreenSize);
}

bool LoadingScreenView::event(QEvent* event)
{
    if (event->type() == QEvent::Paint) {
        QPainter painter(this);
        painter.setLayoutDirection(layoutDirection());
        draw(&painter);
    }

    return QWidget::event(event);
}

void LoadingScreenView::draw(QPainter* painter)
{
    painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

    drawLaunchCard(painter, loadingScreenSize, cornerRadius, trebleClefRect, bassClefRect);
    painter->drawImage(wordmarkRect, m_wordmark.scaled((wordmarkRect.size() * devicePixelRatioF()).toSize(),
                                                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation));

    // Draw the name under the wordmark
    QFont font(project::composer::dialogFonts().heading);
    font.setPixelSize(46);
    painter->setFont(font);
    painter->setPen(nameColor);
    const QString name = muse::qtrc("appshell", "Composer");
    painter->drawText(QPointF((loadingScreenSize.width() - QFontMetricsF(font).horizontalAdvance(name)) / 2.0, nameBaseline), name);

    font = QFont(project::composer::dialogFonts().controls);
    font.setPixelSize(13);
    painter->setFont(font);

    const Qt::Alignment alignment = Qt::AlignVCenter | (layoutDirection() == Qt::RightToLeft ? Qt::AlignLeft : Qt::AlignRight);

    // Draw version number
    painter->setPen(versionColor);
    painter->drawText(versionRect, alignment, muse::qtrc("appshell", "Version %1").arg(application()->productVersion().toString()));

    // Draw website URL
    painter->setPen(websiteColor);
    painter->drawText(websiteRect, alignment, website);
}
