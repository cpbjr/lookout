// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "promptlibrary.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <QUuid>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(PromptLibrary)
};
// Swift's JSONEncoder writes a Date as seconds since 2001-01-01 UTC.
constexpr qint64 Since1970 = 978307200;

QStringList linesOf(const QString &text) {
    QStringList out;
    for (const QString &line : text.split(QLatin1Char('\n')))
        if (const QString t = line.trimmed(); !t.isEmpty())
            out << t;
    return out;
}
} // namespace

QString PromptLibrary::Prompt::displayTitle() const {
    if (const QString t = title.trimmed(); !t.isEmpty())
        return t;
    const QStringList lines = linesOf(text);
    return lines.isEmpty() ? Words::tr("Untitled Prompt") : lines.first().left(80);
}

QString PromptLibrary::Prompt::preview() const {
    QStringList lines = linesOf(text);
    if (title.trimmed().isEmpty() && !lines.isEmpty())
        lines.removeFirst();
    return lines.join(QLatin1Char(' '));
}

QVariant PromptLibrary::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_prompts.size())
        return {};
    const Prompt &p = m_prompts.at(index.row());
    switch (role) {
    case IdRole: return p.id;
    case TitleRole: return p.title;
    case TextRole: return p.text;
    case DisplayTitleRole: return p.displayTitle();
    case PreviewRole: return p.preview();
    }
    return {};
}

QHash<int, QByteArray> PromptLibrary::roleNames() const {
    return {{IdRole, "promptId"}, {TitleRole, "title"}, {TextRole, "text"}, {DisplayTitleRole, "displayTitle"}, {PreviewRole, "preview"}};
}

void PromptLibrary::setPrompts(const QList<Prompt> &prompts) {
    if (prompts == m_prompts)
        return;
    beginResetModel();
    m_prompts = prompts;
    endResetModel();
    emit changed();
}

QString PromptLibrary::add(const QString &title, const QString &text) {
    const QString body = text.trimmed();
    if (body.isEmpty())
        return {};
    const QString name = title.trimmed();
    QList<Prompt> next = m_prompts;
    for (qsizetype i = 0; i < next.size(); ++i)
        if (next.at(i).text.trimmed() == body) {
            Prompt existing = next.takeAt(i);
            if (!name.isEmpty())
                existing.title = name;
            existing.updated = QDateTime::currentDateTimeUtc();
            next.prepend(existing);
            setPrompts(next);
            return existing.id;
        }
    const Prompt prompt{QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper(), name, body, QDateTime::currentDateTimeUtc()};
    next.prepend(prompt);
    setPrompts(next);
    return prompt.id;
}

void PromptLibrary::update(const QString &id, const QString &title, const QString &text) {
    for (qsizetype i = 0; i < m_prompts.size(); ++i) {
        if (m_prompts.at(i).id != id)
            continue;
        if (text.trimmed().isEmpty()) {
            remove(id);
            return;
        }
        QList<Prompt> next = m_prompts;
        next[i].title = title.trimmed();
        next[i].text = text.trimmed();
        next[i].updated = QDateTime::currentDateTimeUtc();
        setPrompts(next);
        return;
    }
}

void PromptLibrary::remove(const QString &id) {
    for (qsizetype i = 0; i < m_prompts.size(); ++i)
        if (m_prompts.at(i).id == id) {
            QList<Prompt> next = m_prompts;
            m_deleted = {{int(i), next.takeAt(i)}};
            setPrompts(next);
            return;
        }
}

void PromptLibrary::undoRemove() {
    QList<Prompt> next = m_prompts;
    for (const Deleted &d : std::as_const(m_deleted)) {
        bool back = false;
        for (const Prompt &p : std::as_const(next))
            back = back || p.id == d.prompt.id;
        if (!back) // one saved again since is left as it is
            next.insert(std::min<qsizetype>(d.index, next.size()), d.prompt);
    }
    m_deleted.clear();
    setPrompts(next);
}

void PromptLibrary::move(int from, int to) {
    if (from < 0 || from >= m_prompts.size() || to < 0 || to >= m_prompts.size() || from == to)
        return;
    QList<Prompt> next = m_prompts;
    next.move(from, to);
    setPrompts(next);
}

bool PromptLibrary::contains(const QString &text) const {
    const QString body = text.trimmed();
    for (const Prompt &p : m_prompts)
        if (p.text.trimmed() == body)
            return true;
    return false;
}

QString PromptLibrary::textOf(const QString &id) const {
    for (const Prompt &p : m_prompts)
        if (p.id == id)
            return p.text;
    return {};
}

QString PromptLibrary::titleOf(const QString &id) const {
    for (const Prompt &p : m_prompts)
        if (p.id == id)
            return p.displayTitle();
    return {};
}

QString PromptLibrary::titleOfRaw(const QString &id) const {
    for (const Prompt &p : m_prompts)
        if (p.id == id)
            return p.title;
    return {};
}

QByteArray PromptLibrary::toData() const {
    QJsonArray list;
    for (const Prompt &p : m_prompts)
        list.append(QJsonObject{{"id", p.id}, {"title", p.title}, {"text", p.text},
                                {"updated", double(p.updated.toMSecsSinceEpoch()) / 1000.0 - double(Since1970)}});
    return QJsonDocument(list).toJson(QJsonDocument::Compact);
}

bool PromptLibrary::fromData(const QByteArray &data) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray())
        return false;
    QList<Prompt> list;
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject o = v.toObject();
        Prompt p{o.value("id").toString().trimmed().toUpper(), o.value("title").toString(), o.value("text").toString(),
                 QDateTime::fromMSecsSinceEpoch(qint64((o.value("updated").toDouble() + double(Since1970)) * 1000.0), QTimeZone::utc())};
        if (p.id.isEmpty() || p.text.trimmed().isEmpty())
            continue;
        list << p;
    }
    setPrompts(list);
    return true;
}
