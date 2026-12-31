// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

#include <functional>

// Raises Omarchy's own notifications, through omarchy-notification-send, so an
// approval looks like the rest of the desktop and its buttons run
// `lookout approve N` or `lookout deny N`.
//
// Each notification has a key ("approval:3", "reply:Home"). One with the same
// key replaces the last, and clear() takes it away once it no longer needs you:
// an approval answered here or elsewhere, a reply you've since seen.
class Notifier : public QObject {
    Q_OBJECT

public:
    explicit Notifier(const QString &self, QObject *parent = nullptr);

    // Tests point this at a fake script.
    void setProgram(const QString &program) { m_program = program; }
    QString program() const { return m_program; }
    // Closes a notification by the id the desktop gave it. By default, over D-Bus; tests watch it.
    void setCloser(std::function<void(uint)> closer) { m_closer = std::move(closer); }

    // The command the gateway wants to run is untrusted text, so it goes in
    // as --body-text (always plain text) and never among a button's words.
    // With openLabel, Open is the first button: a click on the card runs the
    // first one, and a click by chance should open the window, never approve.
    //
    // Omarchy only grew --body-text after 4.6.1; with bodyText false the body follows the headline
    // instead, which every version hands back as the description, plain text too.
    static QStringList approvalArguments(const QString &self, int number, const QString &command, const QString &approveLabel,
                                         const QString &denyLabel, const QString &headline, bool bodyText = true,
                                         const QString &openLabel = QString());
    static QStringList promptArguments(const QString &self, const QString &headline, const QString &openLabel);
    // A reply or a failure: who, what they said (plain text), and a button that opens the window.
    static QStringList messageArguments(const QString &self, const QString &headline, const QString &body,
                                        const QString &openLabel, bool urgent, bool bodyText = true);
    // What a reply's notification says of it: its first words, on one line.
    static QString preview(const QString &text);

    void approval(int number, const QString &gateway, const QString &command);
    // A question or a prompt for a value. Its one button opens the window, where it is answered: a
    // password never goes through a notification.
    void prompt(int number, const QString &gateway, const QString &method);
    // A reply that finished, or a turn that failed, while you weren't looking at the window.
    void reply(const QString &gateway, const QString &bot, const QString &text);
    void failed(const QString &gateway, const QString &bot, const QString &message);
    // A background task that finished or failed while you weren't looking at the window.
    void backgroundFinished(const QString &gateway, const QString &command, bool hasExit, int exitCode,
                            const QString &outputTail);
    // A credit balance warning from the gateway.
    void credits(const QString &gateway, const QString &text, bool urgent);
    // Device Access: an alarm or timer going off, or a draft a bot wrote, under its own key.
    void device(const QString &key, const QString &headline, const QString &body);

    void clear(const QString &key);
    // Every notification whose key starts with the prefix, such as all replies.
    void clearAll(const QString &prefix);

private:
    // The shapes to try for one notification, best first: a sender that refuses the first
    // answers with an error, and the next shape is sent in its place.
    void send(const QString &key, const QList<QStringList> &attempts);
    void sendAttempt(const QString &key, const QList<QStringList> &attempts, int next);

    QString m_self;
    QString m_program = QStringLiteral("omarchy-notification-send");
    std::function<void(uint)> m_closer;
    QHash<QString, uint> m_ids;   // the desktop's id for each key shown
    QSet<QString> m_pending;      // sent, with no id back yet
    QSet<QString> m_cleared;      // cleared while still pending: closed as soon as the id comes
};
