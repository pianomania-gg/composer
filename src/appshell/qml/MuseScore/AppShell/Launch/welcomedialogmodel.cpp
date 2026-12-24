// SPDX-License-Identifier: GPL-3.0-only
#include "welcomedialogmodel.h"

#include <QWindow>

#include "types/translatablestring.h"

#include "project/internal/composerbackgrounddialog.h"

#include "composeraccountmodel.h"

using namespace mu::appshell;
using namespace muse;

// The full-size card is 900 x 575; the main window should show some of itself all round it.
static constexpr QSize FULL_SIZE_WINDOW(960, 640);

WelcomeDialogModel::WelcomeDialogModel(QObject* parent)
    : QObject(parent), Contextable(iocCtxForQmlObject(this))
{
}

void WelcomeDialogModel::load()
{
    const QSize window = mainWindow()->qWindow()->size();
    m_compact = window.width() < FULL_SIZE_WINDOW.width() || window.height() < FULL_SIZE_WINDOW.height();

    m_guideUrl = QString::fromStdString(configuration()->handbookUrl());

    auto actionTitle = [this](const actions::ActionCode& code) {
        return actionsRegister()->action(code).title.qTranslatedWithoutMnemonic();
    };
    m_menuTitles = {
        { "saveOther", MnemonicString(TranslatableString("appshell/menu/file", "Save o&ther")).qTranslatedWithoutMnemonic() },
        { "export", actionTitle("file-export") },
        { "logIn", ComposerAccountModel::logInTitle().qTranslated() },
        { "loggedIn", ComposerAccountModel::loggedInTitle().qTranslated() },
        { "songDetails", actionTitle("composer-song-details") },
        { "exportPianomania", actionTitle("file-export-composer") },
        { "projectProperties", actionTitle("project-properties") },
    };

    m_paintings.clear();
    for (const project::composer::StockPainting& painting : project::composer::stockPaintings()) {
        m_paintings << QVariantMap { { "title", painting.title }, { "url", painting.url } };
    }

    emit loaded();
}

bool WelcomeDialogModel::showOnStartup() const
{
    return configuration()->welcomeDialogShowOnStartup();
}

void WelcomeDialogModel::setShowOnStartup(bool show)
{
    if (show == showOnStartup()) {
        return;
    }

    configuration()->setWelcomeDialogShowOnStartup(show);
    emit showOnStartupChanged();
}
