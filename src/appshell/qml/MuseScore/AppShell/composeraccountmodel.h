// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QObject>
#include <qqmlintegration.h>
#include "project/internal/composersession.h"
#include "types/translatablestring.h"

namespace mu::appshell {
class ComposerAccountModel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    Q_PROPERTY(QString email READ email NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit ComposerAccountModel(QObject* parent = nullptr);
    bool signedIn() const { return project::composer::accountState()->signedIn(); }
    QString email() const { return project::composer::accountState()->email(); }
    QString error() const { return project::composer::accountState()->error(); }
    Q_INVOKABLE void openAccount();
    // The File menu's titles for the account, which the welcome tutorial's picture of that menu repeats.
    static muse::TranslatableString logInTitle() { return muse::TranslatableString("action", "Log in to Pianomania…"); }
    static muse::TranslatableString loggedInTitle() { return muse::TranslatableString("action", "Pianomania account (logged in)…"); }
signals:
    void changed();
};
}
