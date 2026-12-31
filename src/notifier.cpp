// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "notifier.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDebug>
#include <QProcess>

namespace {

// omarchy-notification-send takes the word after the headline as its description unless it is one
// of its own options. A command that reads like one gets a space in front: the sender then keeps it
// as text, and a leading space is not seen in the body.
QString descriptionFor(const QString &body) {
    static const QStringList options{QStringLiteral("-g"),        QStringLiteral("--glyph"),       QStringLiteral("-u"),
                                     QStringLiteral("--urgency"), QStringLiteral("--app-name"),    QStringLiteral("-i"),
                                     QStringLiteral("--icon"),    QStringLiteral("-t"),           QStringLiteral("--expire-time"),
                                     QStringLiteral("--image"),   QStringLiteral("-r"),           QStringLiteral("--replace-id"),
                                     QStringLiteral("-p"),        QStringLiteral("--print-id"),   QStringLiteral("--transient"),
                                     QStringLiteral("--sticky"),  QStringLiteral("--exec"),       QStringLiteral("--action")};
    for (const QString &option : options) {
        if (body == option || body.startsWith(option + QLatin1Char('=')))
            return QLatin1Char(' ') + body;
    }
    return body;
}

} // namespace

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
                                        const QString &denyLabel, const QString &headline, bool bodyText,
                                        const QString &openLabel) {
    const QString n = QString::number(number);
    QStringList arguments{QStringLiteral("--app-name"), QStringLiteral("Lookout"),
                          QStringLiteral("-u"), QStringLiteral("critical"),
                          QStringLiteral("--sticky")};
    if (bodyText)
        arguments << QStringLiteral("--body-text") << command << headline;
    else
        arguments << headline << descriptionFor(command);
    if (!openLabel.isEmpty())
        arguments << QStringLiteral("--action") << openLabel << self << QStringLiteral("open");
    arguments << QStringLiteral("--action") << approveLabel << self << QStringLiteral("approve") << n
              << QStringLiteral("--action") << denyLabel << self << QStringLiteral("deny") << n;
    return arguments;
}

QStringList Notifier::promptArguments(const QString &self, const QString &headline, const QString &openLabel) {
    return {QStringLiteral("--app-name"), QStringLiteral("Lookout"),
            QStringLiteral("-u"), QStringLiteral("critical"),
            QStringLiteral("--sticky"),
            headline,
            QStringLiteral("--action"), openLabel, self, QStringLiteral("open")};
}

QStringList Notifier::messageArguments(const QString &self, const QString &headline, const QString &body,
                                       const QString &openLabel, bool urgent, bool bodyText) {
    QStringList arguments{QStringLiteral("--app-name"), QStringLiteral("Lookout"),
                          QStringLiteral("-u"), urgent ? QStringLiteral("critical") : QStringLiteral("normal")};
    if (bodyText)
        arguments << QStringLiteral("--body-text") << body << headline;
    else
        arguments << headline << body;
    arguments << QStringLiteral("--action") << openLabel << self << QStringLiteral("open");
    return arguments;
}

QString Notifier::preview(const QString &text) {
    QString line = text.simplified();
    if (line.size() > 240)
        line = line.left(239) + QChar(0x2026);
    return line;
}

void Notifier::approval(int number, const QString &gateway, const QString &command) {
    const QString headline = tr("%1 asks to run a command").arg(gateway);
    const QString approve = tr("Approve once");
    const QString deny = tr("Deny");
    send(QStringLiteral("approval:%1").arg(number),
         {approvalArguments(m_self, number, command, approve, deny, headline, true, tr("Open")),
          approvalArguments(m_self, number, command, approve, deny, headline, false, tr("Open"))});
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
    send(QStringLiteral("prompt:%1").arg(number), {promptArguments(m_self, headline, tr("Open"))});
}

void Notifier::reply(const QString &gateway, const QString &bot, const QString &text) {
    const QString body = preview(text);
    const QString headline = bot.isEmpty() ? gateway : bot;
    const QString said = body.isEmpty() ? tr("New reply") : body;
    send(QStringLiteral("reply:") + gateway,
         {messageArguments(m_self, headline, said, tr("Open"), false),
          messageArguments(m_self, headline, said, tr("Open"), false, false)});
}

void Notifier::failed(const QString &gateway, const QString &bot, const QString &message) {
    const QString body = preview(message);
    const QString headline = bot.isEmpty() ? gateway : bot;
    const QString text = body.isEmpty() ? tr("Couldn't finish this reply") : tr("Couldn't finish: %1").arg(body);
    send(QStringLiteral("failed:") + gateway,
         {messageArguments(m_self, headline, text, tr("Open"), true),
          messageArguments(m_self, headline, text, tr("Open"), true, false)});
}

void Notifier::backgroundFinished(const QString &gateway, const QString &command, bool hasExit, int exitCode,
                                  const QString &outputTail) {
    const bool failed = hasExit && exitCode != 0;
    const QString headline = failed ? tr("Background task failed") : tr("Background task finished");
    QString first = command.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (first.isEmpty())
        first = tr("background process");
    if (hasExit)
        first += QLatin1Char(' ') + tr("(exit %1)").arg(exitCode);
    QStringList lines = outputTail.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    lines = lines.mid(qMax<qsizetype>(0, lines.size() - 3));
    for (QString &line : lines)
        line = line.trimmed();
    QString body = first;
    if (!lines.isEmpty())
        body += QLatin1Char('\n') + lines.join(QLatin1Char('\n'));
    if (body.size() > 240)
        body = body.left(239) + QChar(0x2026);
    const QString key = QStringLiteral("background:") + gateway;
    send(key, {messageArguments(m_self, headline, body, tr("Open"), failed),
               messageArguments(m_self, headline, body, tr("Open"), failed, false)});
}

void Notifier::credits(const QString &gateway, const QString &text, bool urgent) {
    const QString body = preview(text).isEmpty() ? tr("Your credit balance changed") : preview(text);
    const QString key = QStringLiteral("credits:") + gateway;
    send(key, {messageArguments(m_self, tr("Credits"), body, tr("Open"), urgent),
               messageArguments(m_self, tr("Credits"), body, tr("Open"), urgent, false)});
}

void Notifier::device(const QString &key, const QString &headline, const QString &body) {
    const QString shown = preview(body);
    send(QStringLiteral("device:") + key, {messageArguments(m_self, headline, shown, tr("Open"), false),
                                           messageArguments(m_self, headline, shown, tr("Open"), false, false)});
}

void Notifier::send(const QString &key, const QList<QStringList> &attempts) {
    m_cleared.remove(key);
    m_pending.insert(key);
    sendAttempt(key, attempts, 0);
}

void Notifier::sendAttempt(const QString &key, const QList<QStringList> &attempts, int next) {
    // -p asks for the desktop's id, so the notification can be replaced or closed later; -r replaces
    // the one already shown under this key.
    QStringList options{QStringLiteral("-p")};
    if (m_ids.contains(key))
        options << QStringLiteral("-r") << QString::number(m_ids.value(key));
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this,
            [this, process, key, attempts, next](int code, QProcess::ExitStatus status) {
                bool ok = false;
                const uint id =
                    QString::fromUtf8(process->readAllStandardOutput()).trimmed().section(QLatin1Char('\n'), -1).toUInt(&ok);
                const QString refused = QString::fromUtf8(process->readAllStandardError()).trimmed();
                process->deleteLater();
                if (status == QProcess::NormalExit && code == 0 && ok && id != 0) {
                    m_pending.remove(key);
                    if (m_cleared.remove(key)) {
                        m_closer(id);
                        return;
                    }
                    m_ids.insert(key, id);
                    return;
                }
                // A sender that exits cleanly without an id was never printing one; only a refusal,
                // such as an option this Omarchy doesn't know, is worth trying another way.
                if (status == QProcess::NormalExit && code == 0) {
                    m_pending.remove(key);
                    return;
                }
                if (next + 1 < attempts.size()) {
                    sendAttempt(key, attempts, next + 1);
                    return;
                }
                m_pending.remove(key);
                qWarning().noquote() << "lookout: no notification was shown:"
                                     << (refused.isEmpty() ? QStringLiteral("the sender failed") : refused);
            });
    connect(process, &QProcess::errorOccurred, this, [this, process, key](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_pending.remove(key);
            qWarning().noquote() << "lookout: no notification was shown:" << m_program << "is not installed";
            process->deleteLater();
        }
    });
    process->start(m_program, options + attempts.at(next));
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
