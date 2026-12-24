// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QPainterPath>
#include <QPushButton>
#include <QRectF>
#include <QString>

namespace mu::project::composer {
// The dark dialogs (Song details, export checks) share the game's fonts, colours and 7° surfaces.
struct DialogFonts {
    QString controls;
    QString title;
    QString rating;
    QString strong;
    QString heading;
};
const DialogFonts& dialogFonts();

// A rounded parallelogram with the game's 7° lean, the same tangent arcs and
// radius clamp as the game's SkewGeometry. The outer dialog stays rectangular.
QPainterPath skewSurface(const QRectF& rect, qreal requestedRadius);

// The game's slanted plate button: green when primary, slate otherwise.
class DialogButton : public QPushButton
{
public:
    DialogButton(const QString& text, bool primary, QWidget* parent);
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QFont labelFont() const;
    bool m_primary;
};

// The dialog ground, label colours, heading and rules, for a dialog with this object name.
QString darkDialogStyleSheet(const QString& dialogObjectName);
}
