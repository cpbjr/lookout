// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <functional>

// What a Bot on this computer may do (docs/own-bots.md): look at and read files in its own folder, and, each time
// after you allow it, write a file there, run a command there or fetch a web page. A path outside its folder is refused.
namespace HostTools {

// The tools as a model is told of them, in OpenAI's shape; anthropic() turns them into Anthropic's.
QJsonArray definitions();
QJsonArray anthropic(const QJsonArray &openai);
// Whether a call waits for your yes, and the words the approval card shows: {command, description}.
bool asks(const QString &name);
QJsonObject request(const QString &name, const QJsonObject &args);
// The one line the tool step shows (a path, a command, an address).
QString context(const QString &name, const QJsonObject &args);
// A path in `folder`, or empty when it would leave it.
QString inside(const QString &folder, const QString &path);

// Runs one call in `folder`; `done` gets the result the model reads (and the step shows).
void run(QNetworkAccessManager *network, const QString &folder, const QString &name, const QJsonObject &args,
         QObject *owner, std::function<void(const QJsonObject &result)> done);

} // namespace HostTools
