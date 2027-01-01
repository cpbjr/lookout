// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>

class QNetworkReply;

// One reply from a model, streamed: Anthropic's Messages API, or any OpenAI-compatible chat completions address
// (OpenAI, OpenRouter, Ollama on this computer, a server of your own). Words arrive as delta(); the reply ends with
// exactly one of finished(), failed() or stopped.
class ModelRun : public QObject {
    Q_OBJECT
public:
    struct Spec {
        QString provider; // "anthropic" or "openai"
        QString baseUrl;  // empty: the provider's own
        QString model;
        QString key;      // empty for Ollama on this computer
    };
    ModelRun(QNetworkAccessManager *network, QObject *parent = nullptr);
    // messages, oldest first, in OpenAI's shape: {role: user|assistant, content}, an assistant's tool_calls
    // [{id, type: function, function: {name, arguments}}] and {role: tool, tool_call_id, content}. `tools` too.
    void start(const Spec &spec, const QString &system, const QJsonArray &messages, const QJsonArray &tools = {});
    // The calls the model asked for when it finished: [{id, name, arguments (an object)}].
    QJsonArray toolCalls() const;
    // OpenAI's messages as Anthropic's: tool calls as tool_use blocks, results as tool_result blocks.
    static QJsonArray anthropicMessages(const QJsonArray &messages);
    void stop();
    QString text() const { return m_text; }
    // The tokens the provider counted for this request: input (cached ones among them), output; all -1 when it said none.
    struct Usage {
        qint64 input = -1, cached = -1, output = -1;
        bool known() const { return input >= 0 || output >= 0; }
    };
    Usage usage() const { return m_usage; }
    // Words for a failure a person can act on: a refused key, an address that doesn't answer, an unknown model.
    static QString failureWords(int status, const QByteArray &body, const QString &network);

signals:
    void delta(const QString &text);
    void finished(const QString &text);
    void failed(const QString &words);

private:
    Usage m_usage;
    void readLines();
    void line(const QByteArray &line);
    QNetworkAccessManager *m_network;
    QPointer<QNetworkReply> m_reply;
    QByteArray m_buffer, m_errorBody;
    QString m_text, m_provider, m_failure;
    struct Call {
        QString id, name, arguments;
    };
    QList<Call> m_calls;
    bool m_done = false;
};
