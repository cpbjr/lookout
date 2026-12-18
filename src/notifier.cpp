// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "notifier.h"

#include <QProcess>

Notifier::Notifier(const QString &self, QObject *parent) : QObject(parent), m_self(self) {}

QStringList Notifier::approvalArguments(const QString &self, int number, const QString &command, const QString &approveLabel,
                                        const QString &denyLabel, const QString &headline) {
    const QString n = QString::number(number);
    return {QStringLiteral("--app-name"), QStringLiteral("Lookout"),
            QStringLiteral("-u"), QStringLiteral("critical"),
            QStringLiteral("--sticky"),
            QStringLiteral("--body-text"), command,
            headline,
            QStringLiteral("--action"), approveLabel, self, QStringLiteral("approve"), n,
            QStringLiteral("--action"), denyLabel, self, QStringLiteral("deny"), n};
}

void Notifier::approval(int number, const QString &gateway, const QString &command) {
    const QStringList arguments = approvalArguments(m_self, number, command, tr("Approve once"), tr("Deny"),
                                                    tr("%1 asks to run a command").arg(gateway));
    QProcess::startDetached(m_program, arguments);
}

QStringList Notifier::promptArguments(const QString &self, const QString &headline, const QString &openLabel) {
    return {QStringLiteral("--app-name"), QStringLiteral("Lookout"),
            QStringLiteral("-u"), QStringLiteral("critical"),
            QStringLiteral("--sticky"),
            headline,
            QStringLiteral("--action"), openLabel, self, QStringLiteral("open")};
}

void Notifier::prompt(const QString &gateway, const QString &method) {
    QString headline;
    if (method == QLatin1String("clarify"))
        headline = tr("%1 has a question for you").arg(gateway);
    else if (method == QLatin1String("vault.save_login"))
        headline = tr("%1 asks for a login").arg(gateway);
    else if (method == QLatin1String("vault.code"))
        headline = tr("%1 asks for a verification code").arg(gateway);
    else
        headline = tr("%1 asks for a password").arg(gateway);
    QProcess::startDetached(m_program, promptArguments(m_self, headline, tr("Open")));
}
