// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class GatewayClient;

// Photos and files for the next message (HQ's spec 1x-attachments): each is made ready on this computer
// first (a photo becomes a JPEG of at most 3072 px with no metadata, so no location goes with it), then
// uploaded to the gateway at once, and attached when the message is sent.
namespace Attachments {

// At most this much per item once prepared, and this many per message (spec §3.9).
constexpr qint64 MaxBytes = 32 * 1024 * 1024;
constexpr int MaxPerMessage = 16;

struct Draft {
    QString id;
    QString kind;       // "image", "file", "folder" or "link"
    QString name;       // the safe name it's uploaded as, a folder's name, or a link's URL
    QString localPath;  // the prepared copy on this computer
    QString folder;     // its staging folder's name on the gateway, a fresh UUID
    QString remotePath; // where the gateway stored it, or a folder's path or a link's URL
    QString refText;    // a folder's @folder: or a link's @url: ref, sent before the words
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
// The Link… dialog's rules (spec 3x-composer §4.2): a bare host gets https://, and only http(s) with a
// character after the slashes is a link.
QString normaliseLink(const QString &text);
bool isLink(const QString &text);
// "https://example.com/a" -> "example.com/a" for the chip.
QString linkDisplay(const QString &url);
// A ref value: bare unless it holds whitespace or one of ()[]{}<>"'`; backticks, else double, else single.
QString formatRef(const QString &value);
QString urlRef(const QString &url);
// The @folder: ref for a folder, relative inside the chat's folder ("." for the folder itself), absolute outside.
QString folderRef(const QString &path, const QString &chatFolder);
// What a stored user row carries: its words, and the photos, files, folders and links it named with @image:,
// @file:, @folder:, @url: and [Image attached at: …] lines, which leave the words (spec §7.1).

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

// Folder… on the + menu (spec 3x-composer §5): folders on the gateway's computer, starting in the chat's own
// folder, else the gateway's default folder, else /.
class AttachmentFolders : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString dir READ dir NOTIFY changed)
    Q_PROPERTY(QString dirShown READ dirShown NOTIFY changed)
    Q_PROPERTY(QVariantList folders READ folders NOTIFY changed)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    // {title, body}; empty while the folder loads or shows.
    Q_PROPERTY(QVariantMap problem READ problem NOTIFY changed)
    Q_PROPERTY(bool showHidden READ showHidden NOTIFY changed)
    Q_PROPERTY(bool canSelect READ canSelect NOTIFY changed)
    Q_PROPERTY(bool mkdirUnsupported READ mkdirUnsupported NOTIFY changed)
    Q_PROPERTY(QString createError READ createError NOTIFY createErrorChanged)

public:
    explicit AttachmentFolders(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client);
    void start(const QString &profile, const QString &chatFolder);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void enter(const QString &path);
    Q_INVOKABLE void up();
    Q_INVOKABLE void toggleHidden();
    Q_INVOKABLE bool validFolderName(const QString &name) const;
    Q_INVOKABLE void create(const QString &name);
    Q_INVOKABLE void clearCreateError();

    bool active() const { return m_active; }
    QString dir() const { return m_dir; }
    QString dirShown() const;
    QVariantList folders() const;
    bool canGoUp() const;
    bool loading() const { return m_loading; }
    QVariantMap problem() const { return m_problem; }
    bool showHidden() const { return m_showHidden; }
    bool canSelect() const;
    bool mkdirUnsupported() const { return m_mkdirUnsupported; }
    QString createError() const { return m_createError; }

signals:
    void changed();
    void createErrorChanged();

private:
    void readDefault(bool fallbackToRoot, bool fromChat);
    void readDir(const QString &path);
    void failRead(int status, const QByteArray &body, bool fromChat);

    QPointer<GatewayClient> m_client;
    QString m_profile;
    QString m_chatFolder;
    QString m_dir;
    QVariantList m_allFolders;
    bool m_active = false;
    bool m_loading = false;
    bool m_showHidden = false;
    bool m_mkdirUnsupported = false;
    QVariantMap m_problem;
    QString m_createError;
    int m_generation = 0;
};
