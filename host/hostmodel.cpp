// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostmodel.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(ModelRun)
};
} // namespace

ModelRun::ModelRun(QNetworkAccessManager *network, QObject *parent) : QObject(parent), m_network(network) {}

void ModelRun::start(const Spec &spec, const QString &system, const QJsonArray &messages) {
    m_provider = spec.provider;
    QString base = spec.baseUrl.trimmed();
    while (base.endsWith(u'/'))
        base.chop(1);
    QNetworkRequest request;
    QJsonObject body{{"model", spec.model}, {"stream", true}};
    if (spec.provider == u"anthropic") {
        request.setUrl(QUrl((base.isEmpty() ? QStringLiteral("https://api.anthropic.com") : base) + QStringLiteral("/v1/messages")));
        request.setRawHeader("x-api-key", spec.key.toUtf8());
        request.setRawHeader("anthropic-version", "2023-06-01");
        body.insert("max_tokens", 8192);
        if (!system.isEmpty())
            body.insert("system", system);
        body.insert("messages", messages);
    } else {
        request.setUrl(QUrl((base.isEmpty() ? QStringLiteral("https://api.openai.com/v1") : base) + QStringLiteral("/chat/completions")));
        if (!spec.key.isEmpty())
            request.setRawHeader("Authorization", "Bearer " + spec.key.toUtf8());
        QJsonArray all;
        if (!system.isEmpty())
            all << QJsonObject{{"role", "system"}, {"content", system}};
        for (const QJsonValue &m : messages)
            all << m;
        body.insert("messages", all);
    }
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "text/event-stream");
    request.setTransferTimeout(120000);
    m_reply = m_network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 400) {
            m_errorBody += m_reply->readAll();
            return;
        }
        m_buffer += m_reply->readAll();
        readLines();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (m_done)
            return;
        m_done = true;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::OperationCanceledError)
            return; // stopped
        if (status >= 400 || (reply->error() != QNetworkReply::NoError && m_text.isEmpty())) {
            m_errorBody += reply->readAll();
            emit failed(failureWords(status, m_errorBody, reply->error() != QNetworkReply::NoError ? reply->errorString() : QString()));
            return;
        }
        m_buffer += reply->readAll() + '\n';
        readLines();
        if (!m_failure.isEmpty())
            emit failed(m_failure);
        else
            emit finished(m_text);
    });
}

void ModelRun::stop() {
    if (m_reply && !m_done) {
        m_done = true;
        m_reply->abort();
    }
}

void ModelRun::readLines() {
    qsizetype at;
    while ((at = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray l = m_buffer.left(at).trimmed();
        m_buffer.remove(0, at + 1);
        if (l.startsWith("data:"))
            line(l.mid(5).trimmed());
    }
}

void ModelRun::line(const QByteArray &data) {
    if (data == "[DONE]" || data.isEmpty())
        return;
    const QJsonObject event = QJsonDocument::fromJson(data).object();
    QString piece;
    if (m_provider == u"anthropic") {
        const QString type = event.value("type").toString();
        if (type == u"content_block_delta" && event.value("delta").toObject().value("type").toString() == u"text_delta")
            piece = event.value("delta").toObject().value("text").toString();
        else if (type == u"error")
            m_failure = event.value("error").toObject().value("message").toString();
    } else {
        if (event.contains("error"))
            m_failure = event.value("error").toObject().value("message").toString();
        const QJsonArray choices = event.value("choices").toArray();
        if (!choices.isEmpty())
            piece = choices.first().toObject().value("delta").toObject().value("content").toString();
    }
    if (!piece.isEmpty()) {
        m_text += piece;
        emit delta(piece);
    }
}

QString ModelRun::failureWords(int status, const QByteArray &body, const QString &network) {
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    QString said = json.value("error").toObject().value("message").toString();
    if (said.isEmpty())
        said = json.value("error").toString();
    said = said.left(300);
    if (status == 401 || status == 403)
        return Words::tr("The model provider refused the key. Check it in Bots on this computer.");
    if (status == 404)
        return said.isEmpty() ? Words::tr("The model provider doesn't know this model.") : said;
    if (status == 429)
        return Words::tr("The model provider is busy or out of credits. Try again in a moment.");
    if (status == 0 && !network.isEmpty())
        return Words::tr("The model's address didn't answer. Check that it is running.");
    return said.isEmpty() ? Words::tr("The model provider couldn't answer.") : said;
}
