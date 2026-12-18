// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "notifier.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QProcess>

Notifier::Notifier(const QString &self, QObject *parent) : QObject(parent), m_self(self) {
    m_closer = [](uint id) {
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"),
                                                           QStringLiteral("/org/freedesktop/Notifications"),
                                                           QStringLiteral("org.freedesktop.Notifications"),
                                                           QStringLiteral("CloseNotification"));
        call << id;
        QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
    };
}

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

QStringList Notifier::promptArguments(const QString &self, const QString &headline, const QString &openLabel) {
    return {QStringLiteral("--app-name"), QStringLiteral("Lookout"),
            QStringLiteral("-u"), QStringLiteral("critical"),
            QStringLiteral("--sticky"),
            headline,
            QStringLiteral("--action"), openLabel, self, QStringLiteral("open")};
}

QStringList Notifier::messageArguments(const QString &self, const QString &headline, const QString &body,
                                       const QString &openLabel, bool urgent) {
    return {QStringLiteral("--app-name"), QStringLiteral("Lookout"),
            QStringLiteral("-u"), urgent ? QStringLiteral("critical") : QStringLiteral("normal"),
            QStringLiteral("--body-text"), body,
            headline,
            QStringLiteral("--action"), openLabel, self, QStringLiteral("open")};
}

QString Notifier::preview(const QString &text) {
    QString line = text.simplified();
    if (line.size() > 240)
        line = line.left(239) + QChar(0x2026);
    return line;
}

void Notifier::approval(int number, const QString &gateway, const QString &command) {
    send(QStringLiteral("approval:%1").arg(number),
         approvalArguments(m_self, number, command, tr("Approve once"), tr("Deny"), tr("%1 asks to run a command").arg(gateway)));
}

void Notifier::prompt(int number, const QString &gateway, const QString &method) {
    QString headline;
    if (method == QLatin1String("clarify"))
        headline = tr("%1 has a question for you").arg(gateway);
    else if (method == QLatin1String("vault.save_login"))
        headline = tr("%1 asks for a login").arg(gateway);
    else if (method == QLatin1String("vault.code"))
        headline = tr("%1 asks for a verification code").arg(gateway);
    else
        headline = tr("%1 asks for a password").arg(gateway);
    send(QStringLiteral("prompt:%1").arg(number), promptArguments(m_self, headline, tr("Open")));
}

void Notifier::reply(const QString &gateway, const QString &bot, const QString &text) {
    const QString body = preview(text);
    send(QStringLiteral("reply:") + gateway,
         messageArguments(m_self, bot.isEmpty() ? gateway : bot, body.isEmpty() ? tr("New reply") : body, tr("Open"), false));
}

void Notifier::failed(const QString &gateway, const QString &bot, const QString &message) {
    const QString body = preview(message);
    send(QStringLiteral("failed:") + gateway,
         messageArguments(m_self, bot.isEmpty() ? gateway : bot,
                          body.isEmpty() ? tr("Couldn't finish this reply") : tr("Couldn't finish: %1").arg(body), tr("Open"), true));
}

void Notifier::send(const QString &key, const QStringList &arguments) {
    m_cleared.remove(key);
    // -p asks for the desktop's id, so the notification can be replaced or closed later; -r replaces
    // the one already shown under this key.
    QStringList options{QStringLiteral("-p")};
    if (m_ids.contains(key))
        options << QStringLiteral("-r") << QString::number(m_ids.value(key));
    auto *process = new QProcess(this);
    m_pending.insert(key);
    connect(process, &QProcess::finished, this, [this, process, key] {
        bool ok = false;
        const uint id = QString::fromUtf8(process->readAllStandardOutput()).trimmed().section(QLatin1Char('\n'), -1).toUInt(&ok);
        process->deleteLater();
        m_pending.remove(key);
        if (!ok || id == 0)
            return;
        if (m_cleared.remove(key)) {
            m_closer(id);
            return;
        }
        m_ids.insert(key, id);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, key](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_pending.remove(key);
            process->deleteLater();
        }
    });
    process->start(m_program, options + arguments);
}

void Notifier::clear(const QString &key) {
    if (m_ids.contains(key))
        m_closer(m_ids.take(key));
    else if (m_pending.contains(key))
        m_cleared.insert(key);
}

void Notifier::clearAll(const QString &prefix) {
    QSet<QString> keys;
    for (auto it = m_ids.cbegin(); it != m_ids.cend(); ++it)
        if (it.key().startsWith(prefix))
            keys.insert(it.key());
    for (const QString &key : std::as_const(m_pending))
        if (key.startsWith(prefix))
            keys.insert(key);
    for (const QString &key : std::as_const(keys))
        clear(key);
}
