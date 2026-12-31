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
    // messages: [{role: user|assistant, content}], oldest first.
    void start(const Spec &spec, const QString &system, const QJsonArray &messages);
    void stop();
    QString text() const { return m_text; }
    // Words for a failure a person can act on: a refused key, an address that doesn't answer, an unknown model.
    static QString failureWords(int status, const QByteArray &body, const QString &network);

signals:
    void delta(const QString &text);
    void finished(const QString &text);
    void failed(const QString &words);

private:
    void readLines();
    void line(const QByteArray &line);
    QNetworkAccessManager *m_network;
    QPointer<QNetworkReply> m_reply;
    QByteArray m_buffer, m_errorBody;
    QString m_text, m_provider, m_failure;
    bool m_done = false;
};
