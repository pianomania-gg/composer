// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QByteArray>
#include <QString>
#include <QJsonObject>
#include <QObject>
#include <stdexcept>
class QWidget;

namespace mu::project::composer {
class AccountState : public QObject {
    Q_OBJECT
public:
    explicit AccountState(QObject* parent = nullptr);
    bool signedIn() const { return !m_uid.isEmpty(); }
    QString email() const { return m_email; }
    QString error() const { return m_error; }
    void refresh();
signals:
    void changed();
private:
    QString m_uid;
    QString m_email;
    QString m_error;
};
AccountState* accountState();
// The signed-in account can't export: it has no Masterworks.
class MasterworksRequired : public std::runtime_error
{
public:
    MasterworksRequired() : std::runtime_error("Composer is not enabled for this account.") {}
};
// Signs in first when no account is saved. Throws MasterworksRequired when the
// account has no Masterworks, and std::runtime_error when the check can't run.
void requireMasterworks(QWidget* parent);
QString currentEmail();
void showAccount(QWidget* parent);
// Signs in to another account. Returns false, after telling the player why, when sign-in fails.
bool switchAccount(QWidget* parent);
QByteArray license(const QString& hash, QWidget* parent);
QString currentUid();
QJsonObject sessionFromFirebaseResponses(const QJsonObject& exchange, const QJsonObject& account,
                                        const QString& uid, const QString& apiKey);
}
