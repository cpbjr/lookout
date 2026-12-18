// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QObject>
#include <QStringList>

// Raises Omarchy's own notifications, through omarchy-notification-send, so an
// approval looks like the rest of the desktop and its buttons run
// `lookout approve N` or `lookout deny N`.
class Notifier : public QObject {
    Q_OBJECT

public:
    explicit Notifier(const QString &self, QObject *parent = nullptr);

    // Tests point this at a fake script.
    void setProgram(const QString &program) { m_program = program; }
    QString program() const { return m_program; }

    // The command the gateway wants to run is untrusted text, so it goes in
    // as --body-text (always plain text) and never among a button's words.
    static QStringList approvalArguments(const QString &self, int number, const QString &command, const QString &approveLabel,
                                         const QString &denyLabel, const QString &headline);

    void approval(int number, const QString &gateway, const QString &command);
    // A question or a prompt for a value. Its one button opens the window, where it is answered: a
    // password never goes through a notification.
    static QStringList promptArguments(const QString &self, const QString &headline, const QString &openLabel);
    void prompt(const QString &gateway, const QString &method);

private:
    QString m_self;
    QString m_program = QStringLiteral("omarchy-notification-send");
};
