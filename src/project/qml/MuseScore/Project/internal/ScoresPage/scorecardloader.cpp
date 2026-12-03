// SPDX-License-Identifier: GPL-3.0-only
#include "scorecardloader.h"

#include "log.h"

using namespace mu::project;

ScoreCardLoader::ScoreCardLoader(QObject* parent)
    : QObject(parent), muse::Contextable(muse::iocCtxForQmlObject(this))
{
}

QString ScoreCardLoader::scorePath() const
{
    return m_scorePath;
}

void ScoreCardLoader::setScorePath(const QString& scorePath)
{
    if (m_scorePath == scorePath) {
        return;
    }

    m_scorePath = scorePath;
    emit scorePathChanged();

    loadCard();
}

QString ScoreCardLoader::composer() const
{
    return m_card.composer;
}

QUrl ScoreCardLoader::background() const
{
    return m_card.background;
}

bool ScoreCardLoader::isLoaded() const
{
    return m_isLoaded;
}

void ScoreCardLoader::loadCard()
{
    setCard(RecentScoreCard(), false);
    if (m_scorePath.isEmpty()) {
        return;
    }

    const QString path = m_scorePath;
    recentFilesController()->scoreCard(path)
    .onResolve(this, [this, path](const RecentScoreCard& card) {
        if (path == m_scorePath) {
            setCard(card, true);
        }
    }).onReject(this, [path](int code, const std::string& error) {
        LOGE() << "Could not read the score details of " << path << ": [" << code << "] " << error;
    });
}

void ScoreCardLoader::setCard(const RecentScoreCard& card, bool loaded)
{
    if (m_isLoaded == loaded && m_card.composer == card.composer && m_card.background == card.background) {
        return;
    }

    m_card = card;
    m_isLoaded = loaded;
    emit cardChanged();
}
