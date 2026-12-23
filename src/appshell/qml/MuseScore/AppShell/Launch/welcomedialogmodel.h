// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QObject>
#include <QVariant>
#include <qqmlintegration.h>

#include "modularity/ioc.h"
#include "ui/imainwindow.h"
#include "ui/iuiactionsregister.h"

#include "iappshellconfiguration.h"

namespace mu::appshell {
class WelcomeDialogModel : public QObject, public muse::Contextable
{
    Q_OBJECT
    QML_ELEMENT

    // The smaller layout, for a main window the full-size card would overhang.
    Q_PROPERTY(bool compact READ compact NOTIFY loaded)
    Q_PROPERTY(bool showOnStartup READ showOnStartup WRITE setShowOnStartup NOTIFY showOnStartupChanged)
    Q_PROPERTY(QString guideUrl READ guideUrl NOTIFY loaded)
    // The File menu's own titles, so the tutorial's picture of it always matches the real menu.
    Q_PROPERTY(QVariantMap menuTitles READ menuTitles NOTIFY loaded)
    // The export dialog's paintings: { title, url }.
    Q_PROPERTY(QVariantList paintings READ paintings NOTIFY loaded)

    muse::GlobalInject<IAppShellConfiguration> configuration;
    muse::ContextInject<muse::ui::IMainWindow> mainWindow = { this };
    muse::ContextInject<muse::ui::IUiActionsRegister> actionsRegister = { this };

public:
    explicit WelcomeDialogModel(QObject* parent = nullptr);

    Q_INVOKABLE void load();

    bool compact() const { return m_compact; }
    bool showOnStartup() const;
    void setShowOnStartup(bool show);
    QString guideUrl() const { return m_guideUrl; }
    QVariantMap menuTitles() const { return m_menuTitles; }
    QVariantList paintings() const { return m_paintings; }

signals:
    void loaded();
    void showOnStartupChanged();

private:
    bool m_compact = false;
    QString m_guideUrl;
    QVariantMap m_menuTitles;
    QVariantList m_paintings;
};
}
