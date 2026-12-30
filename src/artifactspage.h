// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QSet>
#include <QTimeZone>
#include <QTimer>
#include <QUrlQuery>
#include <QVariantMap>
#include <functional>

#include "artifacts.h"

class BotModel;
class GatewayClient;

// One list of the Artifacts page: its pictures, or its file and link rows grouped by day.
class ArtifactModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString key;      // the record's id
        QString kind;     // "image", "file" or "link"
        QString label;
        QString subtitle; // "<chat title> · 6:20 PM"
        QString glyph;
        QString heading;  // the day it sits under
        bool first = false; // the first row under its heading
        QString value;
        QString source;   // a picture's data address, once read
        QString failed;   // why a picture couldn't be shown
    };
    enum Role { KeyRole = Qt::UserRole + 1, KindRole, LabelRole, SubtitleRole, GlyphRole, HeadingRole, FirstRole,
                ValueRole, SourceRole, FailedRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    void set(const QList<Row> &rows);
    // A picture's preview landed, or failed.
    void setPreview(const QString &key, const QString &source, const QString &failed);
    const QList<Row> &rows() const { return m_rows; }

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

// The Artifacts page (HQ's spec 1x-pages §5): the files, pictures and links the bots made or shared, found by
// reading each bot's 50 most recent chats. There's no index on the gateway; the page keeps what it found per chat
// and reads a chat again only when it changed.
class ArtifactsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // "all", "images", "files" or "links".
    Q_PROPERTY(QString filter READ filter NOTIFY listChanged)
    Q_PROPERTY(int total READ total NOTIFY listChanged)
    // Every picture under the filter, for All only the newest 24 (then Show All N Images).
    Q_PROPERTY(int imageCount READ imageCount NOTIFY listChanged)
    Q_PROPERTY(bool imagesCut READ imagesCut NOTIFY listChanged)
    Q_PROPERTY(QStringList empty READ empty NOTIFY listChanged)
    // Words that narrow the list, matched in the name, the path or address, and the chat's title.
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY listChanged)
    // Files and pictures the gateway couldn't find, folded at the end until opened.
    Q_PROPERTY(int unavailableCount READ unavailableCount NOTIFY listChanged)
    Q_PROPERTY(bool unavailableOpen READ unavailableOpen WRITE setUnavailableOpen NOTIFY listChanged)
    Q_PROPERTY(ArtifactModel *images READ images CONSTANT)
    Q_PROPERTY(ArtifactModel *rows READ rows CONSTANT)
    // The file being opened, and the text viewer.
    Q_PROPERTY(QString opening READ opening NOTIFY openingChanged)
    Q_PROPERTY(QVariantMap text READ text NOTIFY textChanged)

public:
    static constexpr int ChatsPerBot = 50;
    static constexpr int ImagesOnAll = 24;
    static constexpr qint64 TextLimit = 2 * 1024 * 1024;
    static constexpr qint64 FileLimit = 32 * 1024 * 1024;

    ArtifactsPage(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);

    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QString filter() const { return m_filter; }
    int total() const { return int(m_found.size()); }
    int imageCount() const { return m_imageCount; }
    bool imagesCut() const { return m_filter == u"all" && m_imageCount > ImagesOnAll; }
    QStringList empty() const;
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    int unavailableCount() const { return m_unavailableCount; }
    bool unavailableOpen() const { return m_unavailableOpen; }
    void setUnavailableOpen(bool open);
    ArtifactModel *images() { return &m_images; }
    ArtifactModel *rows() { return &m_rows; }
    QString opening() const { return m_opening; }
    QVariantMap text() const { return m_text; }

    // The first show after sign-in reads; a later one reads again when the last pass is over a minute old.
    Q_INVOKABLE void show();
    Q_INVOKABLE void hide();
    // Read every chat again, and try the pictures that failed.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void pickFilter(const QString &filter);
    // A picture's tile asks for its preview when it's drawn.
    Q_INVOKABLE void preview(const QString &key);
    // A link opens in the browser; a text file in the viewer; another file is downloaded and handed to its app.
    Q_INVOKABLE void open(const QString &key);
    Q_INVOKABLE void closeText();
    // The path or address, for Copy Path and Copy Link.
    // A picture as its tile shows it: {label, subtitle, source, failed}.
    Q_INVOKABLE QVariantMap imageInfo(const QString &key) const;
    // The picture `step` places before or after this one under the current filter; empty at either end.
    Q_INVOKABLE QString imageNeighbor(const QString &key, int step) const;
    Q_INVOKABLE QString valueOf(const QString &key) const;
    // What Tiles pins: {kind, value, label, profile, sessionId, sessionTitle}; {} for none.
    Q_INVOKABLE QVariantMap recordInfo(const QString &key) const;
    // The "hidden" document HQ syncs: what was removed, as "<profile>\x1f<value>" keys.
    QJsonArray hiddenDocument() const;
    // Another device's removals join this one's.
    void adoptHidden(const QJsonArray &keys);
    Q_INVOKABLE QString copyWord(const QString &key) const;
    // Remove: gone from Artifacts in every chat that names it, kept per gateway; nothing on the gateway changes.
    Q_INVOKABLE QString removeTitle(const QString &key) const;
    Q_INVOKABLE QString removeMessage() const;
    Q_INVOKABLE void remove(const QString &key);
    // Show in Chat: says which chat, for the window to open.
    Q_INVOKABLE void showInChat(const QString &key);

    void connectionReady();
    void reset();
    // Where what was found and what was removed are kept for this gateway; empty keeps nothing.
    void setStore(const QString &directory);
    // For tests: the clock and zone the day headings are said in, and where downloads go.
    void setClock(std::function<QDateTime()> now, const QTimeZone &zone);
    void setDownloadDirectory(const QString &path) { m_downloads = path; }
    // For tests: what the last open handed to its app, instead of opening it.
    void setOpener(std::function<void(const QUrl &)> opener) { m_opener = std::move(opener); }

signals:
    void shownChanged();
    void stateChanged();
    void listChanged();
    void openingChanged();
    void textChanged();
    void notice(const QString &text);
    void openChat(const QString &profile, const QString &id);
    // What was removed changed here (the "hidden" document follows).
    void hiddenChanged();

private:
    struct Chat {
        Artifacts::Session session;
        QString stamp;     // "<message_count>|<last_active>|<title>"
        bool read = false; // its artifacts are what's below
        QList<Artifacts::Record> found;
    };
    void pass();
    void listed();
    void readNext();
    void readPage(const QString &chatKey, int generation, int offset, QList<Artifacts::Record> found);
    void chatDone(const QString &chatKey, int generation, bool ok, const QList<Artifacts::Record> &found);
    void rebuild();
    void finish();
    void saveIndex() const;
    void saveHidden() const;
    bool matches(const Artifacts::Record &r) const;
    static QString hideKey(const Artifacts::Record &r);
    const Artifacts::Record *record(const QString &key) const;
    void openFile(const Artifacts::Record &item, bool text);
    QUrlQuery fileQuery(const Artifacts::Record &record) const;
    QStringList profiles() const;

    GatewayClient *m_client;
    BotModel *m_bots;
    ArtifactModel m_images;
    ArtifactModel m_rows;
    bool m_shown = false;
    bool m_loading = false;
    bool m_loaded = false;
    QString m_error;
    QString m_filter = QStringLiteral("all");
    QString m_search;
    QSet<QString> m_unavailable;
    int m_unavailableCount = 0;
    bool m_unavailableOpen = false;
    QSet<QString> m_hidden;
    QString m_store;
    int m_generation = 0;
    QElapsedTimer m_lastPass;
    // Per "<profile>\x1f<chat id>", across passes.
    QHash<QString, Chat> m_chats;
    QStringList m_queue;      // chats still to read this pass, newest first
    int m_reading = 0;        // reads in flight
    int m_listing = 0;        // profile lists in flight
    QStringList m_failedLists;
    int m_failedChats = 0;
    int m_chatsThisPass = 0;
    QHash<QString, Artifacts::Record> m_byKey;
    QList<Artifacts::Record> m_found;
    int m_imageCount = 0;
    QHash<QString, QString> m_previews;  // key -> data address
    QHash<QString, QString> m_previewFailed;
    QSet<QString> m_previewing;
    QTimer m_landed;          // shows results as they land, at most once a second
    QString m_opening;
    int m_openGeneration = 0;
    QVariantMap m_text;
    QString m_downloads;
    std::function<void(const QUrl &)> m_opener;
    std::function<QDateTime()> m_now = [] { return QDateTime::currentDateTime(); };
    QTimeZone m_zone = QTimeZone::systemTimeZone();
};
