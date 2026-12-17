// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <functional>
#include <optional>

// The running Lookout's door for its own command line and its notification
// buttons: `lookout approve 2` is one JSON line in, one JSON line out, over a
// socket in $XDG_RUNTIME_DIR/lookout that only this user can open.
class ControlServer : public QObject {
    Q_OBJECT

public:
    using Handler = std::function<QJsonObject(const QJsonObject &request)>;

    explicit ControlServer(Handler handler, QObject *parent = nullptr);
    ~ControlServer() override;

    // False with a reason when the folder isn't private, another Lookout
    // already answers there, or the socket can't be made.
    bool listen(const QString &path, QString *error = nullptr);
    QString path() const { return m_path; }

    static QString defaultPath();
    // The client side: nothing when no Lookout answers.
    static std::optional<QJsonObject> ask(const QString &path, const QJsonObject &request, int timeoutMs = 3000,
                                          QString *error = nullptr);

private:
    void serve();

    Handler m_handler;
    QLocalServer m_server;
    QString m_path;
};
