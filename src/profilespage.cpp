// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "profilespage.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

#include "gatewayclient.h"
#include "modelnames.h"

namespace BotProfiles {

namespace {
QString text(const QJsonValue &value) {
    return value.isString() ? value.toString().trimmed() : QString();
}
const QByteArray DraftHeader = "lookout-soul-draft base=";
} // namespace

QList<Row> rows(const QJsonObject &answer) {
    QList<Row> defaults, others;
    QSet<QString> seen;
    for (const QJsonValue &value : answer.value("profiles").toArray()) {
        const QJsonObject o = value.toObject();
        Row row;
        row.name = text(o.value("name"));
        if (row.name.isEmpty() || seen.contains(row.name))
            continue;
        seen.insert(row.name);
        row.path = text(o.value("path"));
        row.isDefault = o.value("is_default").toBool(row.name == u"default") || row.name == u"default";
        row.model = text(o.value("model"));
        row.provider = text(o.value("provider"));
        row.hasSkills = o.value("skill_count").isDouble();
        row.skills = qMax(0, o.value("skill_count").toInt());
        row.displayName = text(o.value("display_name"));
        if (row.displayName.isEmpty())
            row.displayName = text(o.value("bot_title"));
        (row.isDefault ? defaults : others).append(row);
    }
    return defaults + others;
}

bool validName(const QString &name) {
    static const QRegularExpression rule(QStringLiteral("^[a-z0-9][a-z0-9_-]*$"));
    return !name.isEmpty() && name.size() <= 64 && rule.match(name).hasMatch();
}

QString check(const QString &typed, const QString &current, const QStringList &existing) {
    if (typed == current)
        return QStringLiteral("unchanged");
    if (!validName(typed) || typed == u"default")
        return QStringLiteral("invalid");
    return existing.contains(typed) ? QStringLiteral("taken") : QStringLiteral("ok");
}

QString skills(int count) {
    return count == 0 ? QObject::tr("No skills") : QObject::tr("%n skills", nullptr, count);
}

QString line(const Row &row) {
    QStringList parts{row.name};
    if (!row.model.isEmpty())
        parts << ModelNames::displayName(row.model);
    if (row.hasSkills)
        parts << skills(row.skills);
    return parts.join(QStringLiteral(" · "));
}

QString hash(const QString &text) {
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QByteArray encodeDraft(const QString &text, const QString &baseHash) {
    return DraftHeader + baseHash.toLatin1() + '\n' + text.toUtf8();
}

bool decodeDraft(const QByteArray &data, QString *text, QString *baseHash) {
    if (!data.startsWith(DraftHeader))
        return false;
    const qsizetype end = data.indexOf('\n');
    if (end < 0)
        return false;
    const QByteArray base = data.mid(DraftHeader.size(), end - DraftHeader.size());
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
    if (!hex.match(QString::fromLatin1(base)).hasMatch())
        return false;
    *baseHash = QString::fromLatin1(base);
    *text = QString::fromUtf8(data.mid(end + 1));
    return true;
}

bool changedOnGateway(const QString &baseHash, bool baseExists, const QString &now, bool nowExists) {
    // A file that wasn't there and still isn't is unchanged, whatever its empty text.
    if (!baseExists && !nowExists)
        return false;
    return baseExists != nowExists || hash(now) != baseHash;
}

QString deleteMessage(const QString &name) {
    return QObject::tr("%1’s memory, skills, settings and chats are deleted from your gateway. This can’t be undone.").arg(name);
}

QList<ModelChoice> modelChoices(const QJsonObject &answer) {
    QList<ModelChoice> out;
    QSet<QString> seen;
    for (const QJsonValue &value : answer.value("providers").toArray()) {
        const QJsonObject provider = value.toObject();
        const QString slug = provider.value("slug").toString().trimmed();
        if (slug.isEmpty())
            continue;
        const QString shown = ModelNames::plainProviderName(provider.value("name").toString(slug));
        const QString providerName = shown.isEmpty() ? slug : shown;
        for (const QJsonValue &id : provider.value("models").toArray()) {
            const QString model = id.toString().trimmed();
            if (model.isEmpty() || seen.contains(slug + QLatin1Char('\n') + model))
                continue;
            seen.insert(slug + QLatin1Char('\n') + model);
            out.append(ModelChoice{slug, providerName, model, ModelNames::displayName(model)});
        }
    }
    return out;
}

QString modelScope(const QString &title, bool isDefault) {
    const QString name = title.isEmpty() ? QObject::tr("this bot") : title;
    return isDefault
        ? QObject::tr("Applies to %1 only, the same as Settings › Model. A chat can still switch its own model.").arg(name)
        : QObject::tr("Applies to %1 only. A chat can still switch its own model.").arg(name);
}

} // namespace BotProfiles

namespace {
QString segment(const QString &name) {
    return QStringLiteral("/api/profiles/") + QString::fromLatin1(QUrl::toPercentEncoding(name));
}

QString reason(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString()
                                                            : json.value("message").toString(json.value("error").toString());
    return detail.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : detail;
}
} // namespace

ProfilesPage::ProfilesPage(QObject *parent) : QObject(parent) {
    m_draftTimer.setSingleShot(true);
    m_draftTimer.setInterval(1000);
    connect(&m_draftTimer, &QTimer::timeout, this, &ProfilesPage::writeDraft);
}

void ProfilesPage::setNames(const QHash<QString, QString> &names) {
    if (names == m_names)
        return;
    m_names = names;
    emit changed();
}

const BotProfiles::Row *ProfilesPage::find(const QString &name) const {
    for (const BotProfiles::Row &row : m_rows)
        if (row.name == name)
            return &row;
    return nullptr;
}

QString ProfilesPage::title(const QString &name) const {
    if (m_names.contains(name))
        return m_names.value(name);
    if (const BotProfiles::Row *row = find(name); row && !row->displayName.isEmpty())
        return row->displayName;
    if (name == u"default")
        return QStringLiteral("Hermes");
    QStringList words = QString(name).replace(QLatin1Char('_'), QLatin1Char('-')).split(QLatin1Char('-'), Qt::SkipEmptyParts);
    for (QString &word : words)
        word[0] = word[0].toUpper();
    return words.isEmpty() ? name : words.join(QLatin1Char(' '));
}

QVariantList ProfilesPage::modelChoicesVariant() const {
    QVariantList out;
    for (const BotProfiles::ModelChoice &choice : m_modelChoices)
        out.append(QVariantMap{{"provider", choice.provider}, {"providerName", choice.providerName},
                               {"model", choice.model}, {"name", choice.name}});
    return out;
}

QString ProfilesPage::modelScopeText() const {
    const BotProfiles::Row *row = find(m_open);
    return row ? BotProfiles::modelScope(title(row->name), row->isDefault) : QString();
}

QVariantList ProfilesPage::rows() const {
    const QString words = m_query.trimmed().toLower();
    QVariantList out;
    for (const BotProfiles::Row &row : m_rows) {
        const QString shown = title(row.name);
        if (!words.isEmpty()) {
            const QStringList haystack{row.name, shown, row.model, ModelNames::displayName(row.model), row.provider};
            if (std::none_of(haystack.begin(), haystack.end(), [&](const QString &s) { return s.toLower().contains(words); }))
                continue;
        }
        out.append(QVariantMap{{"name", row.name}, {"title", shown}, {"line", BotProfiles::line(row)}, {"isDefault", row.isDefault}});
    }
    return out;
}

QString ProfilesPage::count() const {
    return tr("%n profiles", nullptr, int(m_rows.size()));
}

void ProfilesPage::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query;
    emit changed();
}

QVariantMap ProfilesPage::openRow() const {
    const BotProfiles::Row *row = find(m_open);
    if (!row)
        return {};
    return {{"name", row->name}, {"title", title(row->name)},
            {"model", row->model.isEmpty() ? tr("Not Set") : ModelNames::displayName(row->model)},
            {"provider", row->provider}, {"skills", row->hasSkills ? QString::number(row->skills) : QString()},
            {"path", row->path}, {"isDefault", row->isDefault}};
}

void ProfilesPage::setOnline(bool online) {
    if (online == m_online)
        return;
    m_online = online;
    emit changed();
    // The link is back: a list that failed or went stale reads again by itself.
    if (online && (!m_error.isEmpty() || !m_stale.isEmpty()))
        load();
}

void ProfilesPage::load() {
    if (!m_client)
        return;
    m_client->get(QStringLiteral("/api/profiles"), {}, [this](int status, const QByteArray &body) {
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || !json.value("profiles").isArray()) {
            const QString why = status == 200 ? tr("Your gateway’s answer couldn’t be read.") : reason(status, body);
            if (m_rows.isEmpty())
                m_error = why;
            else
                m_stale = why;
            m_loaded = true;
            emit changed();
            return;
        }
        m_rows = BotProfiles::rows(json);
        m_error.clear();
        m_stale.clear();
        m_loaded = true;
        // A profile deleted elsewhere takes its page with it.
        if (!m_open.isEmpty() && !find(m_open))
            closeProfile();
        emit changed();
    });
}

void ProfilesPage::openProfile(const QString &name) {
    if (!find(name))
        return;
    if (!m_modelState.isEmpty())
        closeModelChooser();
    m_open = name;
    emit changed();
}

void ProfilesPage::closeProfile() {
    closeSoul();
    closeModelChooser();
    m_open.clear();
    emit changed();
}

void ProfilesPage::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

QString ProfilesPage::renameCheck(const QString &typed) const {
    QStringList names;
    for (const BotProfiles::Row &row : m_rows)
        names << row.name;
    return BotProfiles::check(typed, m_open, names);
}

void ProfilesPage::rename(const QString &name, const QString &newName) {
    const BotProfiles::Row *row = find(name);
    if (!m_client || !row || row->isDefault || m_renaming || !m_online)
        return;
    QStringList names;
    for (const BotProfiles::Row &each : m_rows)
        names << each.name;
    const QString verdict = BotProfiles::check(newName, name, names);
    if (verdict == u"taken") {
        emit failed(tr("Couldn’t Rename"), tr("A profile with that name already exists."));
        return;
    }
    if (verdict != u"ok")
        return;
    m_renaming = true;
    emit changed();
    m_client->send("PATCH", segment(name), {}, QJsonObject{{"new_name", newName}}, [this, name, newName](int status, const QByteArray &body) {
        m_renaming = false;
        if (status != 200) {
            const QJsonObject json = QJsonDocument::fromJson(body).object();
            const bool hasDetail = json.value("detail").isString();
            emit changed();
            emit failed(tr("Couldn’t Rename"), !hasDetail && (status == 409 || status == 400)
                                                   ? tr("A profile with that name already exists.") : reason(status, body));
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const QString answered = field(json, "name", newName);
        for (BotProfiles::Row &row : m_rows)
            if (row.name == name) {
                row.name = answered;
                if (!json.value("path").toString().isEmpty())
                    row.path = json.value("path").toString();
            }
        // A draft of the old name's SOUL.md has no file to go back to.
        removeDraft(name);
        if (m_open == name)
            m_open = answered;
        if (m_names.contains(name))
            m_names.insert(answered, m_names.take(name));
        emit changed();
        emit renamed(name, answered);
        emit rosterChanged();
        load();
    });
}

QString ProfilesPage::field(const QJsonObject &json, const char *key, const QString &fallback) {
    const QString value = json.value(QLatin1String(key)).toString().trimmed();
    return value.isEmpty() ? fallback : value;
}

void ProfilesPage::remove(const QString &name) {
    const BotProfiles::Row *row = find(name);
    if (!m_client || !row || row->isDefault || m_deleting || !m_online)
        return;
    const QString shown = title(name);
    m_deleting = true;
    emit changed();
    m_client->send("DELETE", segment(name), {}, {}, [this, name, shown](int status, const QByteArray &body) {
        m_deleting = false;
        // Already gone (deleted elsewhere): this window forgets it too.
        if (status != 200 && status != 404) {
            emit changed();
            emit failed(tr("Couldn’t Delete %1").arg(shown), reason(status, body));
            return;
        }
        m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(), [&](const BotProfiles::Row &r) { return r.name == name; }), m_rows.end());
        removeDraft(name);
        if (m_open == name)
            closeProfile();
        emit changed();
        emit deleted(name);
        emit rosterChanged();
        load();
    });
}

// ---- Instructions (SOUL.md)

QString ProfilesPage::draftPath(const QString &profile) const {
    if (m_store.isEmpty() || profile.isEmpty())
        return {};
    const bool safe = BotProfiles::validName(profile);
    const QString name = safe ? profile : BotProfiles::hash(profile).left(16);
    return QDir(m_store).absoluteFilePath(QStringLiteral("soul-draft-%1.txt").arg(name));
}

void ProfilesPage::writeDraft() {
    const QString path = draftPath(m_open);
    if (path.isEmpty() || m_soulState != u"shown")
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    // A draft that can't be kept isn't worth a notice: the text is still in the editor.
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(BotProfiles::encodeDraft(m_draft, m_baseHash));
    file.commit();
}

void ProfilesPage::removeDraft(const QString &profile) {
    if (profile == m_open)
        m_draftTimer.stop();
    const QString path = draftPath(profile);
    if (!path.isEmpty())
        QFile::remove(path);
}

void ProfilesPage::openSoul() {
    if (!m_client || !find(m_open))
        return;
    const int generation = ++m_soulGeneration;
    const QString profile = m_open;
    m_soulState = QStringLiteral("loading");
    m_soulError.clear();
    m_saveError.clear();
    m_draftOffered = false;
    m_conflict = false;
    emit soulChanged();
    m_client->get(segment(profile) + QStringLiteral("/soul"), {}, [this, generation, profile](int status, const QByteArray &body) {
        if (generation != m_soulGeneration)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200) {
            m_soulState = QStringLiteral("failed");
            m_soulError = status == 404 ? tr("This bot isn’t on your gateway any more.") : reason(status, body);
            emit soulChanged();
            return;
        }
        m_soulText = json.value("content").toString();
        m_soulExists = json.value("exists").isBool() ? json.value("exists").toBool() : !m_soulText.isEmpty();
        m_baseHash = BotProfiles::hash(m_soulText);
        m_soulState = QStringLiteral("shown");
        // What was typed last time and never saved comes back, unless it says what the gateway says.
        const QString path = draftPath(profile);
        QFile file(path);
        QString draft, base;
        if (!path.isEmpty() && file.open(QIODevice::ReadOnly) && BotProfiles::decodeDraft(file.readAll(), &draft, &base)) {
            if (draft != m_soulText) {
                m_draft = draft;
                m_draftOffered = true;
            } else {
                file.close();
                QFile::remove(path);
            }
        }
        emit soulChanged();
    });
}

void ProfilesPage::closeSoul() {
    ++m_soulGeneration;
    m_draftTimer.stop();
    m_soulState.clear();
    m_soulText.clear();
    m_soulError.clear();
    m_saveError.clear();
    m_saving = false;
    m_draftOffered = false;
    m_conflict = false;
    m_draft.clear();
    emit soulChanged();
}

void ProfilesPage::typed(const QString &text) {
    m_draft = text;
    if (text == m_soulText) {
        m_draftTimer.stop();
        removeDraft(m_open);
        return;
    }
    m_draftTimer.start();
}

QString ProfilesPage::restoreDraft() {
    m_draftOffered = false;
    emit soulChanged();
    return m_draft;
}

void ProfilesPage::discardDraft() {
    m_draftOffered = false;
    m_draft.clear();
    removeDraft(m_open);
    emit soulChanged();
}

void ProfilesPage::save(const QString &text) {
    if (!m_client || m_saving || m_soulState != u"shown")
        return;
    const QString profile = m_open;
    const int generation = m_soulGeneration;
    const QString base = m_baseHash;
    const bool baseExists = m_soulExists;
    m_saving = true;
    m_saveError.clear();
    m_pending = text;
    emit soulChanged();
    // Read again first: someone else may have changed it since it was opened.
    m_client->get(segment(profile) + QStringLiteral("/soul"), {}, [this, generation, base, baseExists](int status, const QByteArray &body) {
        if (generation != m_soulGeneration)
            return;
        if (status == 200) {
            const QJsonObject json = QJsonDocument::fromJson(body).object();
            const QString now = json.value("content").toString();
            const bool exists = json.value("exists").isBool() ? json.value("exists").toBool() : !now.isEmpty();
            if (BotProfiles::changedOnGateway(base, baseExists, now, exists)) {
                m_theirs = now;
                m_theirsExist = exists;
                m_saving = false;
                m_conflict = true;
                emit soulChanged();
                return;
            }
        }
        put(m_pending);
    });
}

void ProfilesPage::put(const QString &text) {
    const QString profile = m_open;
    const int generation = m_soulGeneration;
    m_saving = true;
    emit soulChanged();
    m_client->send("PUT", segment(profile) + QStringLiteral("/soul"), {}, QJsonObject{{"content", text}},
                   [this, generation, profile, text](int status, const QByteArray &body) {
        if (generation != m_soulGeneration)
            return;
        m_saving = false;
        if (status != 200) {
            m_saveError = reason(status, body);
            emit soulChanged();
            return;
        }
        m_soulText = text;
        m_soulExists = true;
        m_baseHash = BotProfiles::hash(text);
        m_draft.clear();
        removeDraft(profile);
        emit soulChanged();
        emit soulSaved();
        emit notice(tr("Instructions Saved"));
    });
}

void ProfilesPage::replaceTheirs() {
    if (!m_conflict)
        return;
    m_conflict = false;
    put(m_pending);
}

void ProfilesPage::useTheirs() {
    if (!m_conflict)
        return;
    m_conflict = false;
    m_soulText = m_theirs;
    m_soulExists = m_theirsExist;
    m_baseHash = BotProfiles::hash(m_theirs);
    m_draft.clear();
    removeDraft(m_open);
    emit soulChanged();
    emit soulSaved();
}

void ProfilesPage::cancelConflict() {
    m_conflict = false;
    emit soulChanged();
}

void ProfilesPage::endEditing() {
    m_draft.clear();
    m_saveError.clear();
    removeDraft(m_open);
    emit soulChanged();
}

// ---- A bot's own Default Model

void ProfilesPage::openModelChooser() {
    if (!m_client || !m_online || m_open.isEmpty() || !find(m_open))
        return;
    const int generation = ++m_modelGeneration;
    const QString profile = m_open;
    m_modelState = QStringLiteral("loading");
    m_modelError.clear();
    m_modelChoices.clear();
    m_modelSaveError.clear();
    m_modelConfirm.clear();
    m_modelConfirmTitle.clear();
    m_switching = false;
    emit modelChanged();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    query.addQueryItem(QStringLiteral("explicit_only"), QStringLiteral("1"));
    m_client->get(QStringLiteral("/api/model/options"), query,
                  [this, generation, profile](int status, const QByteArray &body) {
        if (generation != m_modelGeneration || profile != m_open)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || !json.value("providers").isArray()) {
            m_modelState = QStringLiteral("failed");
            const QString detail = json.value("detail").toString().trimmed();
            m_modelError = !detail.isEmpty() ? detail
                : status == 200 ? tr("Your gateway’s answer couldn’t be read.") : reason(status, body);
            emit modelChanged();
            return;
        }
        m_modelChoices = BotProfiles::modelChoices(json);
        m_modelState = QStringLiteral("shown");
        emit modelChanged();
    });
}

void ProfilesPage::closeModelChooser() {
    const bool had = !m_modelState.isEmpty() || m_switching || !m_modelConfirm.isEmpty()
        || !m_modelSaveError.isEmpty();
    ++m_modelGeneration;
    m_modelState.clear();
    m_modelError.clear();
    m_modelChoices.clear();
    m_switching = false;
    m_modelConfirm.clear();
    m_modelConfirmTitle.clear();
    m_modelSaveError.clear();
    m_pendingProvider.clear();
    m_pendingModel.clear();
    if (had)
        emit modelChanged();
}

void ProfilesPage::chooseModel(const QString &provider, const QString &model) {
    if (!m_client || !m_online || m_switching || m_modelState != u"shown"
            || provider.isEmpty() || model.isEmpty() || !find(m_open))
        return;
    m_pendingProvider = provider;
    m_pendingModel = model;
    m_modelSaveError.clear();
    m_modelConfirm.clear();
    m_modelConfirmTitle.clear();
    m_switching = true;
    emit modelChanged();
    postModel(false);
}

void ProfilesPage::postModel(bool confirmed) {
    const QString profile = m_open;
    const int generation = m_modelGeneration;
    const QString provider = m_pendingProvider;
    const QString model = m_pendingModel;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    QJsonObject body{{"scope", QStringLiteral("main")}, {"provider", provider}, {"model", model}};
    if (confirmed)
        body.insert(QStringLiteral("confirm_expensive_model"), true);
    m_client->post(QStringLiteral("/api/model/set"), query, body,
                   [this, generation, profile, provider, model](int status, const QByteArray &body) {
        if (generation != m_modelGeneration || profile != m_open)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status == 200 && json.value("confirm_required").toBool()) {
            m_switching = false;
            m_modelSaveError.clear();
            const QString asked = json.value("confirm_message").toString().trimmed();
            m_modelConfirm = asked.isEmpty() ? tr("This model costs more than most. Use it anyway?") : asked;
            m_modelConfirmTitle = tr("Use %1?").arg(ModelNames::displayName(model));
            emit modelChanged();
            return;
        }
        if (status != 200 || !json.value("ok").toBool(true)) {
            m_switching = false;
            QString why = json.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = json.value("message").toString().trimmed();
            if (why.isEmpty())
                why = status == 200 ? tr("Your gateway refused the change.") : reason(status, body);
            m_modelSaveError = why;
            emit modelChanged();
            return;
        }
        const QString written = field(json, "model", model);
        const QString writtenProvider = field(json, "provider", provider);
        for (BotProfiles::Row &row : m_rows)
            if (row.name == profile) {
                row.model = written;
                row.provider = writtenProvider;
            }
        m_switching = false;
        m_modelConfirm.clear();
        m_modelConfirmTitle.clear();
        m_modelSaveError.clear();
        ++m_modelGeneration;
        m_modelState.clear();
        m_modelError.clear();
        m_modelChoices.clear();
        m_pendingProvider.clear();
        m_pendingModel.clear();
        emit modelChanged();
        emit changed();
    });
}

void ProfilesPage::confirmModel() {
    if (m_modelConfirm.isEmpty() || m_switching)
        return;
    m_modelConfirm.clear();
    m_modelConfirmTitle.clear();
    m_modelSaveError.clear();
    m_switching = true;
    emit modelChanged();
    postModel(true);
}

void ProfilesPage::cancelModelConfirm() {
    if (m_modelConfirm.isEmpty())
        return;
    m_modelConfirm.clear();
    m_modelConfirmTitle.clear();
    m_pendingProvider.clear();
    m_pendingModel.clear();
    emit modelChanged();
}

void ProfilesPage::retryModel() {
    if (m_switching || m_modelSaveError.isEmpty() || m_pendingProvider.isEmpty() || m_pendingModel.isEmpty())
        return;
    m_modelSaveError.clear();
    m_switching = true;
    emit modelChanged();
    postModel(false);
}
