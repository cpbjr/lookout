// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

// Photos and files for the next message (HQ's spec 1x-attachments): each is made ready on this computer
// first (a photo becomes a JPEG of at most 3072 px with no metadata, so no location goes with it), then
// uploaded to the gateway at once, and attached when the message is sent.
namespace Attachments {

// At most this much per item once prepared, and this many per message (spec §3.9).
constexpr qint64 MaxBytes = 32 * 1024 * 1024;
constexpr int MaxPerMessage = 16;

struct Draft {
    QString id;
    QString kind;       // "image" or "file"
    QString name;       // the safe name it's uploaded as
    QString localPath;  // the prepared copy on this computer
    QString folder;     // its staging folder's name on the gateway, a fresh UUID
    QString remotePath; // where the gateway stored it, once uploaded
    QString state;      // "uploading", "uploaded", "waiting" (for the connection) or "failed"
    QString error;      // why it failed, in words
    qint64 size = 0;

    QJsonObject toJson() const;
    static Draft fromJson(const QJsonObject &json);
};

// A name the gateway takes: no quotes, slashes, colons or control characters, at most 180 bytes (spec §5.5).
QString safeName(const QString &name);
// Makes `source` ready to send into `directory`: a photo as above (a PNG with transparency stays a PNG, a
// GIF as it is), anything else copied. False with `error` set when it can't be read or is too big.
bool prepare(const QString &source, const QString &directory, Draft *draft, QString *error);
// The same for a picture pasted or dropped as an image.
bool prepareImage(const QImage &image, const QString &directory, Draft *draft, QString *error);
// The text a message with attachments sends: the files' refs, a blank line, then the words; photos alone ask
// what's in them (spec §3.7).
QString promptText(const QString &typed, const QStringList &fileRefs, bool hasImages);
// What a stored user row carries: its words, and the photos and files it named with @image:, @file: and
// [Image attached at: …] lines, which leave the words (spec §7.1).
struct Parsed {
    QString text;
    QJsonArray attachments; // [{kind, name, path}]
};
Parsed parseUserText(const QString &text);

} // namespace Attachments

// The tray above the composer: what goes with the next message.
class AttachmentTray : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    // Every item is on the gateway, so a message can go.
    Q_PROPERTY(bool ready READ ready NOTIFY changed)

public:
    enum Role { IdRole = Qt::UserRole + 1, KindRole, NameRole, StateRole, ErrorRole, LocalUrlRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_items.size()); }
    bool ready() const;
    const QList<Attachments::Draft> &items() const { return m_items; }
    void append(const Attachments::Draft &draft);
    void update(const Attachments::Draft &draft);
    Attachments::Draft *find(const QString &id);
    void remove(const QString &id);
    // Everything in it, emptied out, as a message takes them.
    QList<Attachments::Draft> take();
    void restore(const QList<Attachments::Draft> &drafts);

signals:
    void changed();

private:
    QList<Attachments::Draft> m_items;
};
