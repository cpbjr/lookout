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

QJsonArray ModelRun::anthropicMessages(const QJsonArray &messages) {
    QJsonArray out;
    for (const QJsonValue &v : messages) {
        const QJsonObject m = v.toObject();
        const QString role = m.value("role").toString();
        if (role == u"tool") {
            const QJsonObject block{{"type", "tool_result"}, {"tool_use_id", m.value("tool_call_id")}, {"content", m.value("content").toString()}};
            // Results of one step go back together, as one message.
            if (!out.isEmpty() && out.last().toObject().value("role") == QJsonValue(QStringLiteral("user"))
                && out.last().toObject().value("content").isArray()) {
                QJsonObject last = out.last().toObject();
                QJsonArray blocks = last.value("content").toArray();
                blocks << block;
                last.insert("content", blocks);
                out[out.size() - 1] = last;
            } else
                out << QJsonObject{{"role", "user"}, {"content", QJsonArray{block}}};
            continue;
        }
        const QJsonArray calls = m.value("tool_calls").toArray();
        if (role == u"assistant" && !calls.isEmpty()) {
            QJsonArray blocks;
            if (!m.value("content").toString().isEmpty())
                blocks << QJsonObject{{"type", "text"}, {"text", m.value("content").toString()}};
            for (const QJsonValue &c : calls) {
                const QJsonObject f = c.toObject().value("function").toObject();
                blocks << QJsonObject{{"type", "tool_use"}, {"id", c.toObject().value("id")}, {"name", f.value("name")},
                                      {"input", QJsonDocument::fromJson(f.value("arguments").toString().toUtf8()).object()}};
            }
            out << QJsonObject{{"role", "assistant"}, {"content", blocks}};
            continue;
        }
        out << QJsonObject{{"role", role}, {"content", m.value("content").toString()}};
    }
    return out;
}

QJsonArray ModelRun::toolCalls() const {
    QJsonArray out;
    for (const Call &c : m_calls)
        if (!c.name.isEmpty())
            out << QJsonObject{{"id", c.id}, {"name", c.name}, {"arguments", QJsonDocument::fromJson(c.arguments.toUtf8()).object()}};
    return out;
}

void ModelRun::start(const Spec &spec, const QString &system, const QJsonArray &messages, const QJsonArray &tools) {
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
        body.insert("messages", anthropicMessages(messages));
        if (!tools.isEmpty()) {
            QJsonArray defs;
            for (const QJsonValue &t : tools) {
                const QJsonObject f = t.toObject().value("function").toObject();
                defs << QJsonObject{{"name", f.value("name")}, {"description", f.value("description")}, {"input_schema", f.value("parameters")}};
            }
            body.insert("tools", defs);
        }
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
        if (!tools.isEmpty())
            body.insert("tools", tools);
        // The last chunk then carries the tokens counted, for Usage and spending limits.
        body.insert("stream_options", QJsonObject{{"include_usage", true}});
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
        const int index = event.value("index").toInt();
        const QJsonObject delta = event.value("delta").toObject();
        if (type == u"content_block_delta" && delta.value("type").toString() == u"text_delta")
            piece = delta.value("text").toString();
        else if (type == u"content_block_start" && event.value("content_block").toObject().value("type").toString() == u"tool_use") {
            const QJsonObject block = event.value("content_block").toObject();
            while (m_calls.size() <= index)
                m_calls << Call{};
            m_calls[index] = Call{block.value("id").toString(), block.value("name").toString(), QString()};
        } else if (type == u"content_block_delta" && delta.value("type").toString() == u"input_json_delta" && index < m_calls.size())
            m_calls[index].arguments += delta.value("partial_json").toString();
        else if (type == u"error")
            m_failure = event.value("error").toObject().value("message").toString();
        // message_start counts what went in; message_delta what came out.
        const QJsonObject used = type == u"message_start" ? event.value("message").toObject().value("usage").toObject()
                                                          : event.value("usage").toObject();
        if (used.contains("input_tokens")) {
            const qint64 read = used.value("cache_read_input_tokens").toInteger(), made = used.value("cache_creation_input_tokens").toInteger();
            m_usage.input = used.value("input_tokens").toInteger() + read + made;
            m_usage.cached = read;
        }
        if (used.contains("output_tokens"))
            m_usage.output = used.value("output_tokens").toInteger();
    } else {
        if (event.contains("error"))
            m_failure = event.value("error").toObject().value("message").toString();
        if (const QJsonObject used = event.value("usage").toObject(); !used.isEmpty()) {
            m_usage.input = used.value("prompt_tokens").toInteger(-1);
            m_usage.output = used.value("completion_tokens").toInteger(-1);
            m_usage.cached = used.value("prompt_tokens_details").toObject().value("cached_tokens").toInteger(-1);
        }
        const QJsonArray choices = event.value("choices").toArray();
        if (!choices.isEmpty()) {
            const QJsonObject delta = choices.first().toObject().value("delta").toObject();
            piece = delta.value("content").toString();
            for (const QJsonValue &v : delta.value("tool_calls").toArray()) {
                const QJsonObject c = v.toObject();
                const int index = c.value("index").toInt();
                if (index < 0 || index > 64)
                    continue;
                while (m_calls.size() <= index)
                    m_calls << Call{};
                if (!c.value("id").toString().isEmpty())
                    m_calls[index].id = c.value("id").toString();
                const QJsonObject f = c.value("function").toObject();
                m_calls[index].name += f.value("name").toString();
                m_calls[index].arguments += f.value("arguments").toString();
            }
        }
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
