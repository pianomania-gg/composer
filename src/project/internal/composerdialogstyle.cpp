// SPDX-License-Identifier: GPL-3.0-only
#include "composerdialogstyle.h"
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <array>
#include <cmath>

static void initDialogResources()
{
    Q_INIT_RESOURCE(composer_song_details);
}

namespace mu::project::composer {
const DialogFonts& dialogFonts()
{
    static const DialogFonts fonts = [] {
        initDialogResources();
        auto load = [](const QString& file) {
            const int id = QFontDatabase::addApplicationFont(":/composer/song-details/" + file);
            return QFontDatabase::applicationFontFamilies(id).value(0);
        };
        return DialogFonts { load("Inter-Regular.ttf"), load("Inter-Medium.ttf"),
                             load("BarlowCondensed-ExtraBoldItalic.ttf"),
                             load("Inter-SemiBold.ttf"), load("Hybrid-Medium.ttf") };
    }();
    return fonts;
}

// Game action/card radii (16/18) are halved for Composer's smaller control scale.
QPainterPath skewSurface(const QRectF& rect, qreal requestedRadius)
{
    const qreal inset = rect.height() * 0.12278456; // tan(7°)
    const std::array<QPointF, 4> corners { QPointF(rect.left() + inset, rect.top()), rect.topRight(),
                                         QPointF(rect.right() - inset, rect.bottom()), rect.bottomLeft() };
    auto length = [](const QPointF& point) { return std::hypot(point.x(), point.y()); };
    std::array<QPointF, 4> previous, next;
    std::array<qreal, 4> halfAngles, tangents;
    qreal radius = qMin(requestedRadius, rect.height() * 0.5);
    for (int i = 0; i < 4; ++i) {
        previous[i] = corners[(i + 3) % 4] - corners[i];
        next[i] = corners[(i + 1) % 4] - corners[i];
        previous[i] /= length(previous[i]);
        next[i] /= length(next[i]);
        const qreal dot = QPointF::dotProduct(previous[i], next[i]);
        halfAngles[i] = std::acos(qBound(qreal(-1), dot, qreal(1))) * 0.5;
        tangents[i] = radius / std::tan(halfAngles[i]);
    }
    qreal factor = 1;
    for (int i = 0; i < 4; ++i) {
        factor = qMin(factor, length(corners[(i + 1) % 4] - corners[i]) / (tangents[i] + tangents[(i + 1) % 4]));
    }
    radius *= factor;
    QPainterPath path;
    constexpr qreal radiansToDegrees = 180.0 / 3.14159265358979323846;
    for (int i = 0; i < 4; ++i) {
        const qreal tangent = radius / std::tan(halfAngles[i]);
        const QPointF entry = corners[i] + previous[i] * tangent;
        QPointF bisector = previous[i] + next[i];
        bisector /= length(bisector);
        const QPointF center = corners[i] + bisector * (radius / std::sin(halfAngles[i]));
        if (i == 0) path.moveTo(entry); else path.lineTo(entry);
        const qreal start = -std::atan2(entry.y() - center.y(), entry.x() - center.x()) * radiansToDegrees;
        const qreal sweep = -(180.0 - 2.0 * halfAngles[i] * radiansToDegrees);
        path.arcTo(QRectF(center.x() - radius, center.y() - radius, radius * 2, radius * 2), start, sweep);
    }
    path.closeSubpath();
    return path;
}

DialogButton::DialogButton(const QString& text, bool primary, QWidget* parent)
    : QPushButton(text, parent), m_primary(primary)
{
    setMinimumSize(primary ? 126 : 104, 42);
    setCursor(Qt::PointingHandCursor);
}

QFont DialogButton::labelFont() const
{
    QFont font(dialogFonts().rating);
    font.setPixelSize(24);
    font.setItalic(true);
    font.setWeight(QFont::ExtraBold);
    return font;
}

QSize DialogButton::sizeHint() const
{
    // The label is painted in the game's display face, wider than the widget font.
    const int label = QFontMetrics(labelFont()).horizontalAdvance(text().toUpper());
    return QSize(qMax(minimumWidth(), label + 44), minimumHeight());
}

void DialogButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF face(1, 1, width() - 2, height() - 5);
    painter.fillPath(skewSurface(face.translated(0, 3), 8), QColor("#02070d"));
    QLinearGradient fill(face.topLeft(), face.bottomLeft());
    fill.setColorAt(0, QColor(m_primary ? (underMouse() ? "#3d9256" : "#347c4a") : "#273443"));
    fill.setColorAt(1, QColor(m_primary ? (isDown() ? "#205b35" : "#29643c") : "#17212d"));
    painter.setPen(QPen(QColor(hasFocus() ? "#ecf2f8" : m_primary ? "#65a878" : "#536377"), hasFocus() ? 2 : 1));
    painter.setBrush(fill);
    painter.drawPath(skewSurface(face, 8));
    painter.setFont(labelFont());
    painter.setPen(QColor("#f1f4f8"));
    painter.drawText(face, Qt::AlignCenter, text().toUpper());
}

QString darkDialogStyleSheet(const QString& dialogObjectName)
{
    return QString(
        "QDialog#%1 { background: #050c14; color: #edf2f8; border: 1px solid #3a4e68; }"
        "QLabel { color: #c7d3e3; font-size: 14px; background: transparent; }"
        "QLabel#composerDialogMessage { color: #edf2f8; font-size: 16px; }"
        "QFrame#composerDialogRule { background: #283648; max-height: 1px; border: none; }").arg(dialogObjectName);
}
}
