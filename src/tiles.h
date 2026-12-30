// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class GatewayClient;
class BotModel;

// Tiles (HQ's pinned artifacts and Tiles pages): a file, picture or link on one bot's computer, pinned to a page of
// tiles. A pin is the file, not one chat's mention of it, so a page its bot rewrites stays one tile and opens as the
// file is now. Kept per gateway, in HQ's own shape, so the "pins" document that follows you between devices reads the
// same on HQ and here.
namespace Tiles {

struct Pin {
    QString id;          // "<profile>\x1f<value>"
    QString kind;        // "image", "file", "link"
    QString value;       // the path or address, as the bot wrote it
    QString label;
    QString profile;
    QString sessionId;   // the newest chat seen naming it
    QString sessionTitle;
    double pinnedAt = 0; // seconds since 1970
    QString size;        // "small", "medium", "tall", "banner", "large", "extraLarge"; "" is small
    QString page;        // "" is Main
    QString title;       // the name you gave it
    QString pageTitle;   // the page's own <title>, tidied
    QString jobId;       // <meta name="hq-tile-job">
    QJsonObject raw;     // as kept, for the fields Lookout doesn't use
};

struct Page {
    QString id;
    QString name;
    QString symbol;
};

QString key(const QString &profile, const QString &value);
Pin pin(const QJsonObject &o);
QJsonObject json(const Pin &p);
Page page(const QJsonObject &o);
QJsonObject json(const Page &p);

// A file's name in words: "revenue-week.html" → "Revenue Week". Small words after the first stay small.
QString pretty(const QString &fileName);
// A page's <title> as a tile's name: whitespace folded, ".html" dropped, nothing without a letter or a number.
QString cleanTitle(const QString &title);
// The tile's name: yours, the page's title, else the file in words (a link keeps its label).
QString name(const Pin &p);
// What a page's start says about its tile.
struct Head {
    QString title;
    QString jobId;
    int refreshSeconds = 0; // <meta name="hq-tile-refresh" content="300">, at least 30
    bool live = false;      // it asks to be read again, or has buttons for its bot
};
Head head(const QString &html);
// An HTML page (drawn as a picture of itself), by its name.
bool isPage(const Pin &p);
// The tile's cells in a grid four wide: {columns, rows}; banner and extra large take the whole width.
QPair<int, int> span(const QString &size, int columns = 4);
QStringList sizes();
QString sizeTitle(const QString &size);

} // namespace Tiles

// The Tiles page: the pages of tiles, the one shown, and each tile with its picture. A page draws itself as a picture
// in a headless Chrome when the computer has one; a page that asks for it (hq-tile-refresh) is read again that often
// while Tiles shows. Pressing a tile opens it as Artifacts does.
class TilesPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(QVariantList pages READ pages NOTIFY changed)
    Q_PROPERTY(QString page READ currentPage WRITE setPage NOTIFY changed)
    // The shown page's tiles: [{id, name, bot, kind, size, columns, rows, picture, live, value}].
    Q_PROPERTY(QVariantList tiles READ tiles NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(QVariantList sizeChoices READ sizeChoices CONSTANT)

public:
    explicit TilesPage(GatewayClient *client, BotModel *bots = nullptr, QObject *parent = nullptr);

    bool shown() const { return m_shown; }
    QVariantList pages() const;
    QString currentPage() const { return m_page; }
    void setPage(const QString &id);
    QVariantList tiles() const;
    int count() const { return int(m_pins.size()); }
    QVariantList sizeChoices() const;
    const QList<Tiles::Pin> &pins() const { return m_pins; }
    const QList<Tiles::Page> &pageList() const { return m_pages; }

    Q_INVOKABLE void show();
    Q_INVOKABLE void hide();
    // Pin {kind, value, label, profile, sessionId, sessionTitle} on the page shown; pinned again it stays one tile.
    Q_INVOKABLE bool pin(const QVariantMap &record);
    Q_INVOKABLE bool isPinned(const QString &profile, const QString &value) const;
    Q_INVOKABLE void unpin(const QString &id);
    Q_INVOKABLE void unpinValue(const QString &profile, const QString &value) { unpin(Tiles::key(profile, value)); }
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE void setSize(const QString &id, const QString &size);
    Q_INVOKABLE void moveToPage(const QString &id, const QString &page);
    // Moves a tile one place earlier (-1) or later (+1) among the page's tiles.
    Q_INVOKABLE void move(const QString &id, int step);
    Q_INVOKABLE QString addPage(const QString &name);
    Q_INVOKABLE void renamePage(const QString &id, const QString &name);
    // Its tiles go to Main.
    Q_INVOKABLE void deletePage(const QString &id);
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void showInChat(const QString &id);
    Q_INVOKABLE void redraw(const QString &id);

    // Kept per gateway: {gateway: {pins: [...], pages: [...]}}.
    QJsonObject saved() const { return m_saved; }
    void setSaved(const QJsonObject &saved);
    void setScope(const QString &gateway);
    // The "pins" document for the gateway in use, as HQ's sync writes it: {pins: [...], pages: [...]}.
    QJsonObject document() const;
    // Another device's copy: `replace` takes it; otherwise both are kept, this one's own on top.
    void adopt(const QJsonObject &document, bool replace);
    // The sync's three ways: 0 replace, 1 first contact (both kept), 2 rebase (this device's changes on top of the
    // other's, against what both last agreed on).
    void adoptSynced(const QJsonObject &document, int merge, const QJsonObject &base);
    void connectionReady();

    // Tests: where pictures and files go, how a page is drawn and how a file opens.
    void setCacheDir(const QString &dir) { m_cache = dir; }
    void setDrawer(std::function<bool(const QString &html, const QString &png, int width, int height)> drawer) { m_drawer = std::move(drawer); }
    void setOpener(std::function<void(const QUrl &)> opener) { m_opener = std::move(opener); }

signals:
    void shownChanged();
    void changed();
    void settingsChanged();
    void notice(const QString &text);
    void openChat(const QString &profile, const QString &id);

private:
    QString cacheDir() const;
    QString botName(const QString &profile) const;
    Tiles::Pin *find(const QString &id);
    QUrlQuery fileQuery(const Tiles::Pin &p) const;
    void store();
    void read(const QString &id);
    void drawAll();
    void scheduleRefresh();
    // Draws the page into png, then calls back with whether it did.
    void drawPage(const QString &html, const QString &png, int width, int height, std::function<void(bool)> done);

    GatewayClient *m_client = nullptr;
    BotModel *m_bots = nullptr;
    bool m_shown = false;
    QString m_scope;
    QJsonObject m_saved;
    QList<Tiles::Pin> m_pins;
    QList<Tiles::Page> m_pages;
    QString m_page = QStringLiteral("main");
    QHash<QString, QString> m_pictures;   // id → file:// or data: address
    QHash<QString, int> m_refresh;        // id → seconds
    QHash<QString, qint64> m_readAt;      // id → ms
    QSet<QString> m_reading;
    QTimer m_tick;
    QString m_cache;
    std::function<bool(const QString &, const QString &, int, int)> m_drawer;
    std::function<void(const QUrl &)> m_opener;
    int m_generation = 0;
};
