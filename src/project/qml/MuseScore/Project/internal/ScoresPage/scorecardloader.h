// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QObject>
#include <QUrl>
#include <qqmlintegration.h>

#include "async/asyncable.h"

#include "irecentfilescontroller.h"
#include "modularity/ioc.h"

namespace mu::project {
// Loads what a Home row shows besides the score's name: its composer and the background it was exported with.
class ScoreCardLoader : public QObject, public muse::async::Asyncable, public muse::Contextable
{
    Q_OBJECT

    Q_PROPERTY(QString scorePath READ scorePath WRITE setScorePath NOTIFY scorePathChanged)
    Q_PROPERTY(QString composer READ composer NOTIFY cardChanged)
    Q_PROPERTY(QUrl background READ background NOTIFY cardChanged)
    Q_PROPERTY(bool isLoaded READ isLoaded NOTIFY cardChanged)

    QML_ELEMENT

    muse::ContextInject<IRecentFilesController> recentFilesController = { this };

public:
    explicit ScoreCardLoader(QObject* parent = nullptr);

    QString scorePath() const;
    void setScorePath(const QString& scorePath);

    QString composer() const;
    QUrl background() const;
    bool isLoaded() const;

signals:
    void scorePathChanged();
    void cardChanged();

private:
    void loadCard();
    void setCard(const RecentScoreCard& card, bool loaded);

    QString m_scorePath;
    RecentScoreCard m_card;
    bool m_isLoaded = false;
};
}
