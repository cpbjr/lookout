// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "importsessions.h"

#include <QJsonArray>
#include <QSet>

#include "diagnostics.h"
#include "gatewayclient.h"
#include "sessions.h"

namespace ImportSessions {

namespace {
QJsonObject withProfile(const QString &profile, QJsonObject params) {
    if (!profile.isEmpty() && profile != QLatin1String("default"))
        params.insert("profile", profile);
    return params;
}
} // namespace

QJsonObject listParams(const QString &profile, const QString &source, int offset, int limit) {
    QJsonObject params{{"limit", limit}};
    if (offset > 0)
        params.insert("offset", offset);
    if (source == QLatin1String("claude") || source == QLatin1String("codex"))
        params.insert("source", source);
    return withProfile(profile, params);
}

QJsonObject oneParams(const QString &profile, const QString &id) {
    return withProfile(profile, QJsonObject{{"id", id}});
}

Row fromJson(const QJsonObject &json) {
    Row row;
    row.id = json.value("id").toVariant().toString();
    row.source = json.value("source").toString();
    row.label = json.value("label").toString();
    row.title = json.value("title").toString().trimmed();
    row.cwd = json.value("cwd").toString();
    row.mtime = json.value("mtime").toDouble();
    row.turns = std::max(0, json.value("turn_count").toInt());
    row.excerpt = json.value("excerpt").toString().simplified();
    return row;
}

QList<Row> merge(const QList<Row> &loaded, const QList<Row> &page) {
    QList<Row> out = loaded;
    QSet<QString> seen;
    for (const Row &row : loaded)
        seen.insert(row.id);
    for (const Row &row : page)
        if (!row.id.isEmpty() && !seen.contains(row.id)) {
            seen.insert(row.id);
            out.append(row);
        }
    return out;
}

QString line(const Row &row, const QDateTime &now) {
    QStringList parts;
    QString folder = row.cwd;
    while (folder.endsWith(u'/') && folder.size() > 1)
        folder.chop(1);
    folder = folder.mid(folder.lastIndexOf(u'/') + 1);
    if (!folder.isEmpty())
        parts << folder;
    parts << QObject::tr("%n messages", "", row.turns);
    const QString when = Sessions::timeLabel(row.mtime, now);
    if (!when.isEmpty())
        parts << when;
    return parts.join(QStringLiteral(" · "));
}

bool matches(const Row &row, const QString &query) {
    const QString q = query.trimmed();
    if (q.isEmpty())
        return true;
    for (const QString &field : {row.title, row.label, row.cwd, row.excerpt})
        if (field.contains(q, Qt::CaseInsensitive))
            return true;
    return false;
}

} // namespace ImportSessions

QVariantList ImportPage::rows() const {
    QVariantList out;
    const QDateTime now = m_now();
    for (const ImportSessions::Row &row : m_rows)
        if (ImportSessions::matches(row, m_query))
            out.append(QVariantMap{{"id", row.id}, {"title", row.title.isEmpty() ? row.label : row.title},
                                   {"line", ImportSessions::line(row, now)}, {"excerpt", row.excerpt}});
    return out;
}

void ImportPage::load(const QString &profile) {
    if (!profile.isEmpty())
        m_profile = profile;
    m_rows.clear();
    m_next = -1;
    m_loaded = false;
    m_error.clear();
    fetch(0);
}

void ImportPage::loadMore() {
    if (m_next >= 0 && !m_loading)
        fetch(m_next);
}

void ImportPage::setSource(const QString &source) {
    if (source == m_source)
        return;
    m_source = source;
    load();
}

void ImportPage::setQuery(const QString &query) {
    m_query = query;
    emit changed();
}

void ImportPage::fetch(int offset) {
    if (!m_client)
        return;
    m_loading = true;
    emit changed();
    const int generation = ++m_generation;
    m_client->call(QStringLiteral("session.foreign.list"), ImportSessions::listParams(m_profile, m_source, offset, 50),
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation)
            return;
        m_loading = false;
        m_loaded = true;
        if (!error.isEmpty()) {
            m_unsupported = error.value("code").toInt() == -32601;
            m_error = Diagnostics::redact(error.value("message").toString());
            emit changed();
            return;
        }
        const QJsonObject answer = result.toObject();
        QList<ImportSessions::Row> page;
        for (const QJsonValue &value : answer.value("sessions").toArray())
            page.append(ImportSessions::fromJson(value.toObject()));
        m_rows = ImportSessions::merge(m_rows, page);
        m_next = answer.value("next_offset").isDouble() ? answer.value("next_offset").toInt() : -1;
        m_host = answer.value("host").toString();
        m_unreadable = answer.value("unreadable").toInt();
        m_error.clear();
        m_unsupported = false;
        emit changed();
    });
}

void ImportPage::openPreview(const QString &id) {
    if (!m_client)
        return;
    QString title;
    for (const ImportSessions::Row &row : m_rows)
        if (row.id == id)
            title = row.title.isEmpty() ? row.label : row.title;
    m_preview = QVariantMap{{"id", id}, {"title", title}, {"messages", QVariantList()}, {"truncated", false},
                            {"already", QString()}, {"status", QStringLiteral("loading")}};
    emit previewChanged();
    const int generation = ++m_previewGeneration;
    m_client->call(QStringLiteral("session.foreign.preview"), ImportSessions::oneParams(m_profile, id),
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_previewGeneration || m_preview.isEmpty())
            return;
        if (!error.isEmpty()) {
            m_preview.insert("status", QStringLiteral("failed"));
            m_preview.insert("reason", Diagnostics::redact(error.value("message").toString()));
            emit previewChanged();
            return;
        }
        const QJsonObject answer = result.toObject();
        QVariantList messages;
        for (const QJsonValue &value : answer.value("messages").toArray()) {
            const QJsonObject m = value.toObject();
            const QString role = m.value("role").toString();
            if (role != QLatin1String("user") && role != QLatin1String("assistant"))
                continue;
            messages.append(QVariantMap{{"mine", role == QLatin1String("user")}, {"text", m.value("content").toString()}});
        }
        m_preview.insert("messages", messages);
        m_preview.insert("truncated", answer.value("truncated").toBool());
        m_preview.insert("already", answer.value("already_imported").isString() ? answer.value("already_imported").toString() : QString());
        m_preview.insert("status", QStringLiteral("ok"));
        emit previewChanged();
    });
}

void ImportPage::closePreview() {
    ++m_previewGeneration;
    m_preview.clear();
    emit previewChanged();
}

void ImportPage::importOpen() {
    if (!m_client || m_preview.isEmpty() || m_importing)
        return;
    const QString already = m_preview.value("already").toString();
    if (!already.isEmpty()) {
        const QString profile = m_profile;
        closePreview();
        emit imported(profile, already);
        return;
    }
    m_importing = true;
    emit previewChanged();
    const QString id = m_preview.value("id").toString();
    const QString profile = m_profile;
    m_client->call(QStringLiteral("session.foreign.import"), ImportSessions::oneParams(profile, id),
                   [this, profile](const QJsonValue &result, const QJsonObject &error) {
        m_importing = false;
        const QString session = result.toObject().value("session_id").toString();
        if (!error.isEmpty() || session.isEmpty()) {
            emit previewChanged();
            emit notice(Diagnostics::failed(tr("Couldn’t Import This Conversation") + QStringLiteral(": ")
                                            + Diagnostics::redact(error.value("message").toString())));
            return;
        }
        closePreview();
        emit imported(profile, session);
    });
}
