// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QWebSocket>
#include <optional>

#include "gatewayclient.h"
#include "presence.h"

// Shared browser (HQ's browser plugin protocol 3): watch a bot's own browser live and take control.
// The wire and parsers come first, then the page's socket and state, then the image provider that draws frames.
namespace BrowserWatch {

constexpr int MaxFrameImage = 4 * 1024 * 1024;
constexpr int MaxMessage = MaxFrameImage + 4096;
constexpr double MaxDimension = 8192;

struct Tab {
    QString id;
    QString title;
    QString url;
};

struct ViewState {
    QList<Tab> tabs;
    QString tab;
    bool follow = true;
    QString control = QStringLiteral("bot"); // bot, waiting or person
    bool mine = false;
    int epoch = -1;
    QString ask;
};

struct FrameBytes {
    int seq = 0;
    QString tab;
    int epoch = -1;
    double width = 0;
    double height = 0;
    QByteArray jpeg;
};

// A browser id is 24 lowercase hex characters.
bool isBrowserId(const QString &id);
// The watch path under a plugin base ("/api/plugins/hermes-hq-browser"), or empty for a bad id.
QString watchPath(const QString &id, const QString &base = QStringLiteral("/api/plugins/hermes-hq-browser"));
// What a typed address means: a URL as is, a bare host as https, anything else a web search.
QString normalizeUrl(const QString &input);
// Clipboard text as `text` messages the plugin takes, at most 50 of them.
QStringList pasteChunks(const QString &text, int size = 2000);
// 1, 2, 4, 8, 10, 10… seconds.
int retryDelayMs(int attempt);

std::optional<ViewState> parseState(const QJsonObject &object);
std::optional<FrameBytes> parseFrame(const QJsonObject &object);

} // namespace BrowserWatch

class BrowserWatchPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY openChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(QString botName READ botName NOTIFY changed)
    Q_PROPERTY(QString rowId READ rowId NOTIFY changed)
    Q_PROPERTY(QString link READ link NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString url READ url NOTIFY changed)
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY changed)
    Q_PROPERTY(QString currentTab READ currentTab NOTIFY changed)
    Q_PROPERTY(QString controlState READ controlState NOTIFY changed)
    Q_PROPERTY(bool mine READ mine NOTIFY changed)
    Q_PROPERTY(bool waiting READ waiting NOTIFY changed)
    Q_PROPERTY(bool someoneElse READ someoneElse NOTIFY changed)
    Q_PROPERTY(bool follow READ follow NOTIFY changed)
    Q_PROPERTY(QString ask READ ask NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(bool ended READ ended NOTIFY changed)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY frameChanged)
    Q_PROPERTY(QString frameSource READ frameSource NOTIFY frameChanged)
    Q_PROPERTY(int pageWidth READ pageWidth NOTIFY frameChanged)
    Q_PROPERTY(int pageHeight READ pageHeight NOTIFY frameChanged)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY frameChanged)

public:
    explicit BrowserWatchPage(QObject *parent = nullptr);

    void setClient(GatewayClient *client);
    void connectionReady();
    void connectionClosed();
    void reset();

    // Open the watch pane for a bot and one of its browser rows (empty id: no browser open).
    bool watchFor(const QString &profile, const QString &botName, const QString &rowId);
    Q_INVOKABLE void close();
    Q_INVOKABLE void retry();

    bool open() const { return m_open; }
    QString profile() const { return m_profile; }
    QString botName() const { return m_botName; }
    QString rowId() const { return m_rowId; }
    QString link() const { return m_link; }
    QString statusText() const;
    QString title() const { return m_state.tabs.isEmpty() ? QString() : currentTitle(); }
    QString url() const { return currentUrl(); }
    QVariantList tabs() const;
    QString currentTab() const { return m_state.tab; }
    QString controlState() const { return m_state.control; }
    bool mine() const { return m_state.mine && m_state.control == QLatin1String("person"); }
    bool waiting() const { return m_state.mine && m_state.control == QLatin1String("waiting"); }
    bool someoneElse() const { return m_state.control != QLatin1String("bot") && !m_state.mine; }
    bool follow() const { return m_state.follow; }
    QString ask() const { return m_state.ask; }
    QString notice() const { return m_notice; }
    bool ended() const { return m_ended; }
    bool hasFrame() const { return !m_image.isNull(); }
    QString frameSource() const;
    int pageWidth() const { return m_pageWidth; }
    int pageHeight() const { return m_pageHeight; }
    int frameCount() const { return m_frameCount; }
    QImage frameImage() const { return m_image; }

    Q_INVOKABLE void takeControl();
    Q_INVOKABLE void giveBack();
    Q_INVOKABLE void followBot();
    Q_INVOKABLE void selectTab(const QString &id);
    Q_INVOKABLE void setViewSize(int width, int height, double scale);
    Q_INVOKABLE void pointer(const QString &type, double x, double y);
    Q_INVOKABLE void scroll(double x, double y, int dx, int dy);
    Q_INVOKABLE void text(const QString &text);
    Q_INVOKABLE void key(const QString &key);
    Q_INVOKABLE void go(const QString &address);
    Q_INVOKABLE void nav(const QString &action);
    Q_INVOKABLE void copy();
    Q_INVOKABLE void selectAll();

signals:
    void openChanged();
    void changed();
    void frameChanged();

private:
    void connectWatch(int generation);
    void checkHealth(const QStringList &candidates, int index, int generation);
    void openSocket(int generation);
    void scheduleRetry(int generation);
    void handleText(const QString &text);
    void flushTyping();
    void sendControl(const QString &type);
    void sendInput(const QJsonObject &input, bool typing = false);
    void sendJson(const QJsonObject &object);
    void closeSocket(bool give);
    QString currentTitle() const;
    QString currentUrl() const;
    void restartWatchdog();

    GatewayClient *m_client = nullptr;
    QWebSocket m_socket;
    QTimer m_retryTimer;
    QTimer m_watchdog;
    BrowserWatch::ViewState m_state;
    QList<QJsonObject> m_pendingTyping;
    QImage m_image;
    QString m_profile;
    QString m_botName;
    QString m_rowId;
    QString m_pluginBase;
    QString m_link = QStringLiteral("idle");
    QString m_notice;
    QString m_viewer;
    int m_generation = 0;
    int m_attempt = 0;
    int m_lastSeq = 0;
    int m_frameFailures = 0;
    int m_pageWidth = 0;
    int m_pageHeight = 0;
    int m_frameCount = 0;
    int m_viewWidthValue = 0;
    int m_viewHeightValue = 0;
    double m_viewScaleValue = 1.0;
    bool m_open = false;
    bool m_pluginMissing = false;
    bool m_ended = false;
    bool m_opening = false;
    bool m_stalled = false;
};

// image://browserwatch/<revision>: the watch page's latest decoded frame.
class BrowserWatchProvider : public QQuickImageProvider {
public:
    explicit BrowserWatchProvider(BrowserWatchPage *page) : QQuickImageProvider(QQuickImageProvider::Image), m_page(page) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    BrowserWatchPage *m_page;
};
