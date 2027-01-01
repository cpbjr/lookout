// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "composerqueue.h"
#include "voicerecord.h"

#include <QJsonObject>
#include <QRegularExpression>

QVariant QueueModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &item = m_items.at(index.row());
    switch (role) {
    case IdRole: return item.id;
    case TextRole: {
        // A voice chat's transcript waits as one line, "Voice Chat · 4:12".
        if (const auto record = VoiceRecord::parse(item.text))
            return record->title();
        return item.text;
    }
    case SendingRole: return item.id == m_sendingId;
    case EditingRole: return item.id == m_editingId;
    case SteerableRole: return item.attachments.isEmpty() && steerable(item.text);
    case AttachmentCountRole: return int(item.attachments.size());
    default: return {};
    }
}

QHash<int, QByteArray> QueueModel::roleNames() const {
    return {{IdRole, "queueId"}, {TextRole, "text"}, {SendingRole, "sending"}, {EditingRole, "editing"},
            {SteerableRole, "steerable"}, {AttachmentCountRole, "attachmentCount"}};
}

int QueueModel::indexOf(const QString &id) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (m_items.at(row).id == id)
            return row;
    return -1;
}

QString QueueModel::textOf(const QString &id) const {
    const int row = indexOf(id);
    return row < 0 ? QString() : m_items.at(row).text;
}

const QueueModel::Item *QueueModel::item(const QString &id) const {
    const int row = indexOf(id);
    return row < 0 ? nullptr : &m_items.at(row);
}

QString QueueModel::add(const QString &text, bool atFront, const QJsonArray &attachments) {
    const Item item{QStringLiteral("queued-%1").arg(m_next++), text, attachments};
    const int row = atFront ? 0 : int(m_items.size());
    beginInsertRows({}, row, row);
    m_items.insert(row, item);
    endInsertRows();
    emit changed();
    return item.id;
}

void QueueModel::remove(const QString &id) {
    const int row = indexOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    if (m_editingId == id)
        m_editingId.clear();
    if (m_sendingId == id)
        m_sendingId.clear();
    if (m_items.isEmpty())
        m_paused = false; // nothing is held back any more
    emit changed();
}

QueueModel::Item QueueModel::takeFirst() {
    if (m_items.isEmpty())
        return {};
    const Item first = m_items.first();
    remove(first.id);
    return first;
}

void QueueModel::moveToFront(const QString &id) {
    const int row = indexOf(id);
    if (row <= 0)
        return;
    beginMoveRows({}, row, row, {}, 0);
    m_items.move(row, 0);
    endMoveRows();
    emit changed();
}

void QueueModel::move(int from, int to) {
    if (from < 0 || to < 0 || from >= m_items.size() || to >= m_items.size() || from == to)
        return;
    const int destination = to > from ? to + 1 : to;
    if (!beginMoveRows({}, from, from, {}, destination))
        return;
    m_items.move(from, to);
    endMoveRows();
    emit changed();
}

void QueueModel::setText(const QString &id, const QString &text) {
    const int row = indexOf(id);
    if (row < 0 || m_items.at(row).text == text)
        return;
    m_items[row].text = text;
    rowChanged(id);
}

void QueueModel::setPaused(bool paused) {
    paused = paused && !m_items.isEmpty();
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit changed();
}

void QueueModel::setEditingId(const QString &id) {
    if (m_editingId == id)
        return;
    const QString was = m_editingId;
    m_editingId = id;
    rowChanged(was);
    rowChanged(id);
}

void QueueModel::setSendingId(const QString &id) {
    if (m_sendingId == id)
        return;
    const QString was = m_sendingId;
    m_sendingId = id;
    rowChanged(was);
    rowChanged(id);
}

void QueueModel::clear() {
    beginResetModel();
    m_items.clear();
    m_paused = false;
    m_editingId.clear();
    m_sendingId.clear();
    endResetModel();
    emit changed();
}

QJsonArray QueueModel::toJson() const {
    QJsonArray rows;
    for (const Item &item : m_items) {
        QJsonObject row{{"text", item.text}};
        if (!item.attachments.isEmpty())
            row.insert("attachments", item.attachments);
        rows.append(row);
    }
    return rows;
}

void QueueModel::fromJson(const QJsonArray &rows) {
    beginResetModel();
    m_items.clear();
    m_editingId.clear();
    m_sendingId.clear();
    for (const QJsonValue &row : rows) {
        const QString text = row.toObject().value("text").toString();
        const QJsonArray attachments = row.toObject().value("attachments").toArray();
        if (!text.trimmed().isEmpty() || !attachments.isEmpty())
            m_items.append({QStringLiteral("queued-%1").arg(m_next++), text, attachments});
    }
    // Brought back from before a restart: nothing goes out until someone says so (spec 3x, §16.2).
    m_paused = !m_items.isEmpty();
    endResetModel();
    emit changed();
}

bool QueueModel::isSlashCommand(const QString &text) {
    static const QRegularExpression slash(QStringLiteral("^/[^\\s/]*(?:\\s|$)"));
    return slash.match(text).hasMatch();
}

bool QueueModel::steerable(const QString &text) {
    const QString trimmed = text.trimmed();
    // A voice chat's transcript asks the bot not to answer: typed into a running reply, it would silence it.
    return !trimmed.isEmpty() && !isSlashCommand(trimmed) && !trimmed.startsWith(VoiceRecord::MarkLead);
}

void QueueModel::rowChanged(const QString &id) {
    const int row = indexOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row));
    emit changed();
}
