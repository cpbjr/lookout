// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "attachments.h"

#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>

namespace Attachments {

QJsonObject Draft::toJson() const {
    return {{"id", id}, {"kind", kind}, {"name", name}, {"local", localPath}, {"folder", folder},
            {"path", remotePath}, {"state", state}, {"size", size}};
}

Draft Draft::fromJson(const QJsonObject &json) {
    Draft draft;
    draft.id = json.value("id").toString();
    draft.kind = json.value("kind").toString();
    draft.name = json.value("name").toString();
    draft.localPath = json.value("local").toString();
    draft.folder = json.value("folder").toString();
    draft.remotePath = json.value("path").toString();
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

Parsed parseUserText(const QString &text) {
    static const QRegularExpression imageRef(QStringLiteral("^@image:(`[^`\\n]+`|\"[^\"\\n]+\"|'[^'\\n]+'|\\S+)$"));
    static const QRegularExpression hint(QStringLiteral("^\\[Image attached at: (.+)\\]$"));
    static const QRegularExpression fileRef(QStringLiteral("^@(file|folder):(`[^`\\n]+`|\"[^\"\\n]+\"|'[^'\\n]+'|\\S+)$"));
    const auto unquote = [](QString value) {
        if (value.size() >= 2 && (value.startsWith('`') || value.startsWith('"') || value.startsWith('\'')) && value.endsWith(value.at(0)))
            value = value.mid(1, value.size() - 2);
        return value;
    };
    const auto named = [](const QString &kind, const QString &path) {
        const QString name = QFileInfo(path).fileName();
        return QJsonObject{{"kind", kind}, {"name", name.isEmpty() ? QStringLiteral("Photo") : name}, {"path", path}};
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
                files.append(named(m.captured(1) == QLatin1String("folder") ? QStringLiteral("folder") : QStringLiteral("file"),
                                   unquote(m.captured(2))));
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
