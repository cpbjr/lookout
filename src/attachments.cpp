// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "attachments.h"

#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "diagnostics.h"
#include "gatewayclient.h"
#include "workspace.h"

namespace Attachments {

QJsonObject Draft::toJson() const {
    return {{"id", id}, {"kind", kind}, {"name", name}, {"local", localPath}, {"folder", folder},
            {"path", remotePath}, {"ref", refText}, {"state", state}, {"size", size}};
}

Draft Draft::fromJson(const QJsonObject &json) {
    Draft draft;
    draft.id = json.value("id").toString();
    draft.kind = json.value("kind").toString();
    draft.name = json.value("name").toString();
    draft.localPath = json.value("local").toString();
    draft.folder = json.value("folder").toString();
    draft.remotePath = json.value("path").toString();
    draft.refText = json.value("ref").toString();
    draft.state = json.value("state").toString();
    draft.size = json.value("size").toInteger();
    return draft;
}

QString safeName(const QString &name) {
    QString out;
    for (const QChar c : QFileInfo(name).fileName())
        if (c.unicode() >= 0x20 && c.unicode() != 0x7f && !QStringLiteral("\"\\/:").contains(c))
            out += c;
    out = out.trimmed();
    if (out.isEmpty() || out == QLatin1String(".") || out == QLatin1String(".."))
        out = QStringLiteral("file");
    while (out.toUtf8().size() > 180) {
        // Shortened before its extension, so it keeps its kind.
        const QString suffix = QFileInfo(out).suffix();
        QString stem = QFileInfo(out).completeBaseName();
        stem.chop(1);
        out = suffix.isEmpty() || stem.isEmpty() ? out.left(out.size() - 1) : stem + QLatin1Char('.') + suffix;
    }
    return out;
}

namespace {
Draft fresh(const QString &kind, const QString &name) {
    Draft draft;
    draft.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    draft.folder = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    draft.kind = kind;
    draft.name = safeName(name);
    draft.state = QStringLiteral("uploading");
    return draft;
}

// A photo at most 3072 px on its long side, turned the way it was taken, saved without metadata.
bool writePhoto(QImage image, const QString &path, bool keepPng, QString *error) {
    // Only the pixels: a picture read from a file carries its text fields (a place, a camera, a comment),
    // and Qt's writers would copy them out again.
    if (image.colorCount() > 0)
        image = image.convertToFormat(image.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    const QColorSpace space = image.colorSpace();
    image = QImage(image.constBits(), image.width(), image.height(), image.bytesPerLine(), image.format()).copy();
    image.setColorSpace(space);
    if (image.width() > 3072 || image.height() > 3072)
        image = image.scaled(3072, 3072, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImageWriter writer(path, keepPng ? "png" : "jpeg");
    if (!keepPng) {
        writer.setQuality(85);
        if (image.hasAlphaChannel())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!writer.write(image)) {
        *error = writer.errorString();
        return false;
    }
    return true;
}

bool hasRealTransparency(const QImage &image) {
    if (!image.hasAlphaChannel())
        return false;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x)
            if (qAlpha(line[x]) < 255)
                return true;
    }
    return false;
}
} // namespace

bool prepare(const QString &source, const QString &directory, Draft *draft, QString *error) {
    const QFileInfo info(source);
    if (!info.isFile() || !info.isReadable()) {
        *error = QObject::tr("Lookout can't read “%1”.").arg(info.fileName());
        return false;
    }
    QDir().mkpath(directory);
    QImageReader reader(source);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format().toLower();
    const bool photo = !format.isEmpty() && format != "svg" && format != "pdf" && reader.canRead();
    if (photo && format == "gif") {
        *draft = fresh(QStringLiteral("image"), info.fileName());
    } else if (photo) {
        const QImage image = reader.read();
        if (image.isNull()) {
            *error = QObject::tr("Lookout can't read “%1”.").arg(info.fileName());
            return false;
        }
        const bool keepPng = format == "png" && hasRealTransparency(image);
        *draft = fresh(QStringLiteral("image"), info.completeBaseName() + (keepPng ? QStringLiteral(".png") : QStringLiteral(".jpg")));
        draft->localPath = directory + QLatin1Char('/') + draft->id + QLatin1Char('-') + draft->name;
        if (!writePhoto(image, draft->localPath, keepPng, error))
            return false;
        draft->size = QFileInfo(draft->localPath).size();
    } else {
        *draft = fresh(QStringLiteral("file"), info.fileName());
    }
    if (draft->localPath.isEmpty()) {
        if (info.size() > MaxBytes) {
            *error = QObject::tr("“%1” is over 32 MB.").arg(info.fileName());
            return false;
        }
        draft->localPath = directory + QLatin1Char('/') + draft->id + QLatin1Char('-') + draft->name;
        if (!QFile::copy(source, draft->localPath)) {
            *error = QObject::tr("Lookout can't read “%1”.").arg(info.fileName());
            return false;
        }
        draft->size = info.size();
    }
    QFile::setPermissions(draft->localPath, QFile::ReadOwner | QFile::WriteOwner);
    if (draft->size > MaxBytes) {
        QFile::remove(draft->localPath);
        *error = QObject::tr("“%1” is over 32 MB.").arg(info.fileName());
        return false;
    }
    return true;
}

bool prepareImage(const QImage &image, const QString &directory, Draft *draft, QString *error) {
    if (image.isNull()) {
        *error = QObject::tr("There's no picture to paste.");
        return false;
    }
    QDir().mkpath(directory);
    const bool keepPng = hasRealTransparency(image);
    *draft = fresh(QStringLiteral("image"), keepPng ? QStringLiteral("Pasted image.png") : QStringLiteral("Pasted image.jpg"));
    draft->localPath = directory + QLatin1Char('/') + draft->id + QLatin1Char('-') + draft->name;
    if (!writePhoto(image, draft->localPath, keepPng, error))
        return false;
    QFile::setPermissions(draft->localPath, QFile::ReadOwner | QFile::WriteOwner);
    draft->size = QFileInfo(draft->localPath).size();
    return true;
}

QString promptText(const QString &typed, const QStringList &fileRefs, bool hasImages) {
    QStringList refs;
    for (const QString &ref : fileRefs)
        if (!ref.isEmpty())
            refs << ref;
    QStringList parts;
    if (!refs.isEmpty())
        parts << refs.join(QLatin1Char('\n'));
    if (!typed.trimmed().isEmpty())
        parts << typed.trimmed();
    const QString text = parts.join(QStringLiteral("\n\n"));
    return text.isEmpty() && hasImages ? QStringLiteral("What do you see in this image?") : text;
}

QString normaliseLink(const QString &text) {
    const QString t = text.trimmed();
    static const QRegularExpression scheme(QStringLiteral(R"R(^[a-z][a-z\d+.-]*://)R"), QRegularExpression::CaseInsensitiveOption);
    if (t.isEmpty() || t.contains(QRegularExpression(QStringLiteral("\\s"))) || scheme.match(t).hasMatch())
        return t;
    const QString lower = t.toLower();
    for (const QString &prefix : {QStringLiteral("mailto:"), QStringLiteral("tel:"), QStringLiteral("data:"),
                                  QStringLiteral("blob:"), QStringLiteral("file:")})
        if (lower.startsWith(prefix))
            return t;
    qsizetype end = 0;
    while (end < t.size() && !QStringLiteral("/?#").contains(t.at(end)))
        ++end;
    const QString host = t.left(end);
    static const QRegularExpression hostName(QStringLiteral(R"R(^(?:[a-z\d](?:[a-z\d-]*[a-z\d])?\.)+[a-z]{2,}(?::\d{1,5})?$)R"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression ipv4(QStringLiteral(R"(^\d{1,3}(?:\.\d{1,3}){3}(?::\d{1,5})?$)"));
    if (hostName.match(host).hasMatch() || ipv4.match(host).hasMatch())
        return QStringLiteral("https://") + t;
    return t;
}

bool isLink(const QString &text) {
    static const QRegularExpression http(QStringLiteral("^https?://."), QRegularExpression::CaseInsensitiveOption);
    return http.match(text).hasMatch();
}

QString linkDisplay(const QString &url) {
    QString shown = url;
    for (const QString &prefix : {QStringLiteral("https://"), QStringLiteral("http://")})
        if (shown.startsWith(prefix, Qt::CaseInsensitive)) {
            shown.remove(0, prefix.size());
            break;
        }
    return shown;
}

QString formatRef(const QString &value) {
    static const QRegularExpression special(QStringLiteral(R"([\s()\[\]{}<>"'`])"));
    if (!special.match(value).hasMatch())
        return value;
    if (!value.contains(u'`'))
        return u'`' + value + u'`';
    if (!value.contains(u'"'))
        return u'"' + value + u'"';
    if (!value.contains(u'\''))
        return u'\'' + value + u'\'';
    return value;
}

QString urlRef(const QString &url) {
    return QStringLiteral("@url:") + formatRef(url);
}

QString folderRef(const QString &path, const QString &chatFolder) {
    const QString folder = Workspace::folder(path);
    const QString chat = Workspace::folder(chatFolder);
    QString rel = folder;
    if (!chat.isEmpty()) {
        if (folder == chat)
            rel = QStringLiteral(".");
        else if (folder.startsWith(chat + u'/'))
            rel = folder.mid(chat.size() + 1);
    }
    return QStringLiteral("@folder:") + formatRef(rel);
}

Parsed parseUserText(const QString &text) {
    static const QRegularExpression imageRef(QStringLiteral("^@image:(`[^`\\n]+`|\"[^\"\\n]+\"|'[^'\\n]+'|\\S+)$"));
    static const QRegularExpression hint(QStringLiteral("^\\[Image attached at: (.+)\\]$"));
    static const QRegularExpression fileRef(QStringLiteral("^@(file|folder|url):(`[^`\\n]+`|\"[^\"\\n]+\"|'[^'\\n]+'|\\S+)$"));
    const auto unquote = [](QString value) {
        if (value.size() >= 2 && (value.startsWith('`') || value.startsWith('"') || value.startsWith('\'')) && value.endsWith(value.at(0)))
            value = value.mid(1, value.size() - 2);
        return value;
    };
    const auto named = [](const QString &kind, const QString &path) {
        if (kind == QLatin1String("link"))
            return QJsonObject{{"kind", kind}, {"name", path}, {"path", path}};
        const QString name = QFileInfo(path).fileName();
        const QString fallback = kind == QLatin1String("folder") ? QStringLiteral("Folder") : QStringLiteral("Photo");
        return QJsonObject{{"kind", kind}, {"name", name.isEmpty() ? fallback : name}, {"path", path}};
    };
    Parsed parsed;
    QStringList kept;
    QJsonArray files;
    QJsonArray images;
    bool leading = true; // @file: refs count only before the words start
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (const auto m = imageRef.match(line); m.hasMatch()) {
            images.append(named(QStringLiteral("image"), unquote(m.captured(1))));
            continue;
        }
        if (const auto m = hint.match(line); m.hasMatch()) {
            images.append(named(QStringLiteral("image"), m.captured(1).trimmed()));
            continue;
        }
        if (leading) {
            if (const auto m = fileRef.match(line); m.hasMatch()) {
                const QString rawKind = m.captured(1);
                const QString kind = rawKind == QLatin1String("url") ? QStringLiteral("link") : rawKind;
                files.append(named(kind, unquote(m.captured(2))));
                continue;
            }
            if (line.isEmpty())
                continue;
            leading = false;
        }
        kept << raw;
    }
    if (!images.isEmpty())
        kept.removeIf([](const QString &line) { return line.trimmed() == QLatin1String("[screenshot]") || line.trimmed() == QLatin1String("[image]"); });
    parsed.text = kept.join(QLatin1Char('\n')).trimmed();
    // The question a photo sent alone asks is not shown: the photo is the message.
    if (!images.isEmpty() && parsed.text == QLatin1String("What do you see in this image?"))
        parsed.text.clear();
    for (const QJsonValue &image : images)
        parsed.attachments.append(image);
    for (const QJsonValue &file : files)
        parsed.attachments.append(file);
    return parsed;
}

} // namespace Attachments

QVariant AttachmentTray::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Attachments::Draft &draft = m_items.at(index.row());
    switch (role) {
    case IdRole: return draft.id;
    case KindRole: return draft.kind;
    case NameRole: return draft.name;
    case StateRole: return draft.state;
    case ErrorRole: return draft.error;
    case LocalUrlRole: return QUrl::fromLocalFile(draft.localPath);
    default: return {};
    }
}

QHash<int, QByteArray> AttachmentTray::roleNames() const {
    return {{IdRole, "draftId"}, {KindRole, "kind"}, {NameRole, "name"}, {StateRole, "uploadState"}, {ErrorRole, "error"},
            {LocalUrlRole, "localUrl"}};
}

bool AttachmentTray::ready() const {
    return std::all_of(m_items.cbegin(), m_items.cend(), [](const Attachments::Draft &d) { return d.state == QLatin1String("uploaded"); });
}

void AttachmentTray::append(const Attachments::Draft &draft) {
    beginInsertRows({}, int(m_items.size()), int(m_items.size()));
    m_items.append(draft);
    endInsertRows();
    emit changed();
}

void AttachmentTray::update(const Attachments::Draft &draft) {
    for (int row = 0; row < m_items.size(); ++row) {
        if (m_items.at(row).id != draft.id)
            continue;
        m_items[row] = draft;
        emit dataChanged(index(row), index(row));
        emit changed();
        return;
    }
}

Attachments::Draft *AttachmentTray::find(const QString &id) {
    for (Attachments::Draft &draft : m_items)
        if (draft.id == id)
            return &draft;
    return nullptr;
}

void AttachmentTray::remove(const QString &id) {
    for (int row = 0; row < m_items.size(); ++row) {
        if (m_items.at(row).id != id)
            continue;
        beginRemoveRows({}, row, row);
        m_items.removeAt(row);
        endRemoveRows();
        emit changed();
        return;
    }
}

QList<Attachments::Draft> AttachmentTray::take() {
    beginResetModel();
    const QList<Attachments::Draft> taken = m_items;
    m_items.clear();
    endResetModel();
    emit changed();
    return taken;
}

void AttachmentTray::restore(const QList<Attachments::Draft> &drafts) {
    beginResetModel();
    m_items = drafts + m_items;
    endResetModel();
    emit changed();
}

void AttachmentFolders::setClient(GatewayClient *client) {
    m_client = client;
}

namespace {

QUrlQuery folderQuery(const QString &profile) {
    QUrlQuery q;
    if (!profile.isEmpty() && profile != QLatin1String("default"))
        q.addQueryItem(QStringLiteral("profile"), profile);
    return q;
}

QString answerDetail(int status, const QByteArray &body) {
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString() : json.value("error").toString();
    if (!detail.isEmpty())
        return detail;
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    return QObject::tr("Your gateway answered %1.").arg(status);
}

bool missingFolder(const QString &text) {
    const QString reason = text.trimmed();
    return reason.startsWith(QLatin1String("ENOENT")) || reason.startsWith(QLatin1String("ENOTDIR"));
}

bool deniedFolder(const QString &text) {
    const QString reason = text.trimmed();
    return reason.startsWith(QLatin1String("EACCES")) || reason.startsWith(QLatin1String("EPERM"));
}

} // namespace

void AttachmentFolders::start(const QString &profile, const QString &chatFolder) {
    ++m_generation;
    m_profile = profile;
    m_chatFolder = Workspace::folder(chatFolder);
    m_active = true;
    m_loading = true;
    m_showHidden = false;
    m_mkdirUnsupported = false;
    m_problem.clear();
    m_dir.clear();
    m_allFolders.clear();
    m_createError.clear();
    emit createErrorChanged();
    emit changed();
    if (!m_client) {
        m_loading = false;
        m_problem = {{"title", tr("Couldn’t Load This Folder")}, {"body", tr("Your gateway didn’t answer.")}};
        emit changed();
        return;
    }
    if (!m_chatFolder.isEmpty()) {
        readDir(m_chatFolder);
        return;
    }
    readDefault(true, false);
}

void AttachmentFolders::stop() {
    ++m_generation;
    if (!m_active && !m_loading)
        return;
    m_active = false;
    m_loading = false;
    m_problem.clear();
    m_allFolders.clear();
    emit changed();
}

void AttachmentFolders::readDefault(bool fallbackToRoot, bool fromChat) {
    if (!m_client)
        return;
    const int generation = m_generation;
    m_loading = true;
    emit changed();
    m_client->get(QStringLiteral("/api/fs/default-cwd"), folderQuery(m_profile),
                  [this, generation, fallbackToRoot, fromChat](int status, const QByteArray &body) {
        if (generation != m_generation || !m_active)
            return;
        const QString cwd = status == 200 ? QJsonDocument::fromJson(body).object().value("cwd").toString() : QString();
        const QString path = Workspace::folder(cwd);
        if (!path.isEmpty()) {
            readDir(path);
            return;
        }
        if (fallbackToRoot) {
            readDir(QStringLiteral("/"));
            return;
        }
        m_loading = false;
        m_dir.clear();
        m_problem = fromChat ? QVariantMap{{"title", tr("This Folder Isn’t There Any More")}, {"body", QString()}}
                             : QVariantMap{{"title", tr("Couldn’t Load This Folder")}, {"body", answerDetail(status, body)}};
        emit changed();
    });
}

void AttachmentFolders::readDir(const QString &path) {
    if (!m_client)
        return;
    const QString wanted = Workspace::folder(path);
    if (wanted.isEmpty()) {
        m_loading = false;
        m_problem = {{"title", tr("Couldn’t Load This Folder")}, {"body", tr("That isn’t a folder.")}};
        emit changed();
        return;
    }
    const int generation = m_generation;
    m_dir = wanted;
    m_loading = true;
    m_problem.clear();
    m_allFolders.clear();
    emit changed();
    QUrlQuery q = folderQuery(m_profile);
    q.addQueryItem(QStringLiteral("path"), wanted);
    m_client->get(QStringLiteral("/api/fs/list"), q, [this, generation, wanted](int status, const QByteArray &body) {
        if (generation != m_generation || !m_active)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const QString error = json.value("error").isString() ? json.value("error").toString() : QString();
        if (status == 200 && error.isEmpty()) {
            m_loading = false;
            m_problem.clear();
            QList<QVariantMap> folders;
            for (const QJsonValue &value : json.value("entries").toArray()) {
                const QJsonObject e = value.toObject();
                if (!e.value("isDirectory").toBool())
                    continue;
                const QString name = e.value("name").toString();
                const QString entryPath = e.value("path").toString();
                if (name.isEmpty() || entryPath.isEmpty())
                    continue;
                folders.append({{"name", name}, {"path", entryPath}});
            }
            std::stable_sort(folders.begin(), folders.end(), [](const QVariantMap &a, const QVariantMap &b) {
                return QString::localeAwareCompare(a.value("name").toString().toLower(), b.value("name").toString().toLower()) < 0;
            });
            m_allFolders.clear();
            for (const QVariantMap &folder : std::as_const(folders))
                m_allFolders.append(folder);
            emit changed();
            return;
        }
        // A chat folder that has gone falls back to the gateway's default folder, without an alert.
        if (wanted == m_chatFolder && (missingFolder(error) || status == 404)) {
            m_chatFolder.clear();
            readDefault(true, true);
            return;
        }
        failRead(status, body, wanted == m_chatFolder);
    });
}

void AttachmentFolders::failRead(int status, const QByteArray &body, bool fromChat) {
    m_loading = false;
    m_allFolders.clear();
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString code = json.value("error").isString() ? json.value("error").toString() : QString();
    const QString detail = answerDetail(status, body);
    if (missingFolder(code) || (status == 404 && !fromChat)) {
        m_problem = {{"title", tr("This Folder Isn’t There Any More")}, {"body", QString()}};
    } else if (deniedFolder(code) || status == 403) {
        m_problem = {{"title", tr("Your Gateway Can’t Open This Folder")}, {"body", QString()}};
    } else if (status == 0) {
        m_problem = {{"title", tr("Couldn’t Load This Folder")}, {"body", tr("The computer running Hermes didn’t answer in time.")}};
    } else {
        QString reason = detail.simplified();
        if (reason.size() > 160)
            reason = reason.left(159) + QChar(0x2026);
        m_problem = {{"title", tr("Couldn’t Load This Folder")}, {"body", reason}};
    }
    emit changed();
}

void AttachmentFolders::retry() {
    if (!m_active || m_loading)
        return;
    if (!m_dir.isEmpty()) {
        readDir(m_dir);
        return;
    }
    if (!m_chatFolder.isEmpty()) {
        readDir(m_chatFolder);
        return;
    }
    readDefault(true, false);
}

void AttachmentFolders::enter(const QString &path) {
    const QString wanted = Workspace::folder(path);
    if (!m_active || wanted.isEmpty())
        return;
    readDir(wanted);
}

void AttachmentFolders::up() {
    if (!m_active)
        return;
    const QString parent = Workspace::parent(m_dir);
    if (!parent.isEmpty())
        readDir(parent);
}

void AttachmentFolders::toggleHidden() {
    m_showHidden = !m_showHidden;
    emit changed();
}

bool AttachmentFolders::validFolderName(const QString &name) const {
    const QString trimmed = name.trimmed();
    return !trimmed.isEmpty() && trimmed != QLatin1String(".") && trimmed != QLatin1String("..")
        && !trimmed.contains(u'/') && !trimmed.contains(u'\\');
}

void AttachmentFolders::create(const QString &name) {
    if (!m_active || !m_client || !validFolderName(name))
        return;
    const QString trimmed = name.trimmed();
    const QString target = m_dir == QLatin1String("/") ? QStringLiteral("/") + trimmed : m_dir + u'/' + trimmed;
    const int generation = m_generation;
    m_createError.clear();
    emit createErrorChanged();
    m_client->post(QStringLiteral("/api/files/mkdir"), folderQuery(m_profile), QJsonObject{{"path", target}},
                   [this, generation, target](int status, const QByteArray &body) {
        if (generation != m_generation || !m_active)
            return;
        if (status >= 200 && status < 300) {
            readDir(target);
            return;
        }
        if (status == 404 || status == 405) {
            m_mkdirUnsupported = true;
            m_createError = tr("This gateway can’t make folders from Lookout.");
        } else {
            QString reason = answerDetail(status, body).simplified();
            if (reason.size() > 160)
                reason = reason.left(159) + QChar(0x2026);
            m_createError = reason;
        }
        emit changed();
        emit createErrorChanged();
    });
}

void AttachmentFolders::clearCreateError() {
    if (m_createError.isEmpty())
        return;
    m_createError.clear();
    emit createErrorChanged();
}

QString AttachmentFolders::dirShown() const {
    return m_dir; // the full path is shown, middle-truncated in the sheet
}

QVariantList AttachmentFolders::folders() const {
    if (m_showHidden)
        return m_allFolders;
    QVariantList out;
    for (const QVariant &value : m_allFolders) {
        const QVariantMap folder = value.toMap();
        if (!folder.value("name").toString().startsWith(u'.'))
            out.append(folder);
    }
    return out;
}

bool AttachmentFolders::canGoUp() const {
    return !m_dir.isEmpty() && m_dir != QLatin1String("/");
}

bool AttachmentFolders::canSelect() const {
    return m_active && !m_loading && m_problem.isEmpty() && !m_dir.isEmpty();
}
