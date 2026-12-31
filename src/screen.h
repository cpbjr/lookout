// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QWebSocket>
#include <functional>
#include <optional>

#include "gatewayclient.h"
#include "rfb.h"

// Bot Screen (HQ's spec 3x-screen): watch the whole computer a bot works on, take control of its pointer and
// keyboard, give it back; and where the gateway has no live screen, the bot's latest screenshots instead.
namespace Screen {

struct Lease {
    QString holder = QStringLiteral("agent"); // agent or human
    QString hash;                             // a human holder is named by the hash of its viewer id
    int epoch = 0;
};

struct Status {
    QString profileKey;
    bool supported = false;
    bool installed = false;
    bool running = false;
    QString display;
    QString geometry;
    QString installCommand;
    QString blocker;
    QString placement;
    std::optional<Lease> lease;
    bool isMac() const { return display == QLatin1String("This Mac"); }
    bool isBlocked() const { return !running && !blocker.isEmpty(); }
};

std::optional<Lease> parseLease(const QJsonValue &value);
std::optional<Status> parseStatus(const QJsonValue &value);
// First 12 hex characters of SHA-256 of the viewer id.
QString viewerHash(const QString &id);
bool holds(const std::optional<Lease> &lease, const QString &hash);
// unknown, unavailable, unsupported, missing, off, live, human (this viewer) or other (another person).
QString tone(bool unavailable, const std::optional<Status> &status, const QString &hash);
// What the Screen entry opens for a tone: live, screenshots or "" (unknown), and what to remember for the gateway.
QString kind(const QString &tone, const QString &remembered, QString *remember);
QString menuTitle(const QString &kind);
// "This Mac · 1920×1080": an X display number (":7") is left out.
QString screenLabel(const std::optional<Status> &status);
// ws(s)://<gateway><prefix>/api/display/ws?display_ticket=<ticket>; empty for any other path.
QUrl socketUrl(const QUrl &base, const QString &path, const QString &ticket);
// Text the gateway wrote, with the plugin's old name taken out.
QString plain(const QString &text);
// "<text without its trailing period>."
QString sentence(const QString &text);
// Older Hermes has no display.*: -32601, or a message that says so.
bool unavailable(const QJsonObject &error);
// The lease still names an earlier id of this app's (this run): the new id takes it back.
bool shouldReclaim(const QString &priorHash, const QString &mintedHash, const std::optional<Lease> &lease, const QString &ownHash);

// The latest screenshot a bot took, from its stored chat or a live tool event.
struct Shot {
    QString id;
    QString source; // a gateway path or a data: URL
    QString caption;
    double at = 0;  // seconds
};
bool isScreenshotTool(const QString &name);
QString shotCaption(const QString &tool, const QJsonObject &args);
// A stored result's screenshot path: JSON with meta.screenshot_path or screenshot_path, or "screenshot saved to <path>".
QString storedScreenshot(const QJsonValue &result);
std::optional<Shot> latestShot(const QJsonArray &rows);
std::optional<Shot> liveShot(const QJsonObject &payload, double now);
// "just now", "12 s ago", "3 min ago", "2 h ago", else a short date.
QString shotAge(double at, double now);
// The Mac setup card's readiness line from the helper health and display status.
QString readinessMessage(const QJsonObject *health, const std::optional<Status> &status);
// 0 none, 1 Mac, 2 Windows: where the bot's files say its computer runs.
int hostKind(const QStringList &paths);

} // namespace Screen

class ScreenPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY openChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(QString botName READ botName NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY changed)
    // connecting, noAnswer, screenshots, missing, off, attaching, live, stopped
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString heading READ heading NOTIFY changed)
    Q_PROPERTY(QString body READ body NOTIFY changed)
    Q_PROPERTY(QString footnote READ footnote NOTIFY changed)
    Q_PROPERTY(QString installCommand READ installCommand NOTIFY changed)
    Q_PROPERTY(bool starting READ starting NOTIFY changed)
    Q_PROPERTY(QString errorText READ errorText NOTIFY changed)
    Q_PROPERTY(QStringList notes READ notes NOTIFY changed)
    Q_PROPERTY(QString pill READ pill NOTIFY changed)
    Q_PROPERTY(QString controlLine READ controlLine NOTIFY changed)
    Q_PROPERTY(bool mine READ mine NOTIFY changed)
    Q_PROPERTY(bool heldBefore READ heldBefore NOTIFY changed)
    Q_PROPERTY(bool someoneElse READ someoneElse NOTIFY changed)
    Q_PROPERTY(bool canTakeControl READ canTakeControl NOTIFY changed)
    Q_PROPERTY(QString takeLabel READ takeLabel NOTIFY changed)
    Q_PROPERTY(bool mac READ mac NOTIFY changed)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY frameChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY frameChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY frameChanged)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY frameChanged)
    // The latest screenshots view.
    Q_PROPERTY(QString shotLine READ shotLine NOTIFY shotChanged)
    Q_PROPERTY(bool hasShot READ hasShot NOTIFY shotChanged)
    Q_PROPERTY(QString shotCaption READ shotCaptionText NOTIFY shotChanged)
    // The Mac setup card (HQ's spec docs/spec/3x-screen §5.13).
    Q_PROPERTY(QString setupHeading READ setupHeading NOTIFY changed)
    Q_PROPERTY(QString setupPrimary READ setupPrimary NOTIFY changed)
    Q_PROPERTY(QString setupCheck READ setupCheck NOTIFY changed)
    Q_PROPERTY(QString setupMessage READ setupMessage NOTIFY changed)
    Q_PROPERTY(QString setupError READ setupError NOTIFY changed)
    Q_PROPERTY(bool setupWindows READ setupWindows NOTIFY changed)
    Q_PROPERTY(bool setupNeedsUpdate READ setupNeedsUpdate NOTIFY changed)
    Q_PROPERTY(bool setupButtonsShown READ setupButtonsShown NOTIFY changed)
    Q_PROPERTY(bool setupPointsShown READ setupPointsShown NOTIFY changed)
    Q_PROPERTY(bool setupUpdateShown READ setupUpdateShown NOTIFY changed)
    Q_PROPERTY(bool setupMessageShown READ setupMessageShown NOTIFY changed)
    Q_PROPERTY(bool setupErrorShown READ setupErrorShown NOTIFY changed)
    Q_PROPERTY(bool setupEnabled READ setupEnabled NOTIFY changed)
    Q_PROPERTY(bool setupRequested READ setupRequested NOTIFY changed)
    Q_PROPERTY(bool setupBusy READ setupBusy NOTIFY changed)
    Q_PROPERTY(bool setupChecking READ setupChecking NOTIFY changed)
    Q_PROPERTY(bool controlSetupOpen READ controlSetupOpen NOTIFY changed)
    Q_PROPERTY(bool enableControlRow READ enableControlRow NOTIFY changed)

public:
    explicit ScreenPage(GatewayClient *client, QObject *parent = nullptr);
    ~ScreenPage() override;

    // The gateway whose remembered kinds and holds are used.
    void setScope(const QString &gateway);
    QJsonObject saved() const { return m_saved; }
    void setSaved(const QJsonObject &saved);
    // Whether a session belongs to a bot in this run (the chat open on it, a reply still running).
    void setSessionOwner(std::function<bool(const QString &sessionId, const QString &profile)> owner) { m_owner = std::move(owner); }
    void setSetupRequester(std::function<void(const QString &profile, bool resume, std::function<void(const QString &error)>)> requester) {
        m_setupRequester = std::move(requester);
    }
    void connectionReady();
    void connectionClosed();
    void reset();
    // Tests: shorter waits (status, first picture, the stuck rule, retry).
    void setTiming(int statusMs, int pictureMs, int stuckMs, int retryMs, int pollMs);

    // Opens the Screen for a bot.
    bool openFor(const QString &profile, const QString &botName);
    Q_INVOKABLE void close();
    // The kind the menu names for a bot: live, screenshots or "" (not known yet).
    Q_INVOKABLE QString kindFor(const QString &profile);
    Q_INVOKABLE QString menuTitleFor(const QString &profile) { return Screen::menuTitle(kindFor(profile)); }

    Q_INVOKABLE void retry();
    Q_INVOKABLE void start();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void takeControl();
    Q_INVOKABLE void giveBack();
    Q_INVOKABLE void endTheirControl();
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE void copyInstall();
    Q_INVOKABLE void requestSetup();
    Q_INVOKABLE void checkSetup();
    Q_INVOKABLE void openControlSetup();
    Q_INVOKABLE void closeControlSetup();
    // The window is shown (true) or hidden or minimised: a stream out of view pauses and comes back by itself.
    Q_INVOKABLE void setOnView(bool on);
    // Input, in the screen's own pixels, sent only while this viewer holds control.
    Q_INVOKABLE void pointer(int x, int y, int buttons);
    Q_INVOKABLE void wheel(int x, int y, int steps);
    void key(quint32 keysym, bool down);
    // The clipboard: on a Mac the remote clipboard is set and Super+V pressed; anything else is typed.
    Q_INVOKABLE bool paste();
    bool pasteText(const QString &text);

    bool open() const { return m_open; }
    QString profile() const { return m_profile; }
    QString botName() const { return m_botName; }
    QString title() const;
    QString subtitle() const;
    QString state() const { return m_state; }
    QString heading() const;
    QString body() const;
    QString footnote() const;
    QString installCommand() const { return m_status ? m_status->installCommand : QString(); }
    bool starting() const { return m_starting; }
    QString errorText() const { return m_error; }
    QStringList notes() const;
    QString pill() const { return m_pill; }
    QString controlLine() const;
    bool mine() const { return Screen::holds(lease(), m_viewerHash); }
    bool heldBefore() const;
    bool someoneElse() const;
    bool canTakeControl() const;
    QString takeLabel() const { return heldBefore() ? tr("Resume Control") : tr("Take Control"); }
    bool mac() const { return m_status && m_status->isMac(); }
    bool hasFrame() const { return !m_frame.isNull(); }
    int frameWidth() const { return m_frame.width(); }
    int frameHeight() const { return m_frame.height(); }
    int frameCount() const { return m_frameCount; }
    QImage frame() const { return m_frame; }
    QString shotLine() const;
    bool hasShot() const { return !m_shotImage.isNull(); }
    QString shotCaptionText() const;
    QImage shotImage() const { return m_shotImage; }
    QString setupHeading() const;
    QString setupPrimary() const;
    QString setupCheck() const { return m_setupChecking ? tr("Checking…") : tr("Check Setup"); }
    QString setupMessage() const { return m_setupMessage; }
    QString setupError() const { return m_setupError; }
    bool setupWindows() const { return m_setupHost == 2 && !m_controlSetupOpen; }
    bool setupNeedsUpdate() const { return m_unavailable.contains(m_profile); }
    bool setupButtonsShown() const { return !setupWindows(); }
    bool setupPointsShown() const { return !setupWindows(); }
    bool setupUpdateShown() const { return setupNeedsUpdate() && !setupWindows(); }
    bool setupMessageShown() const { return !setupWindows() && !m_setupMessage.isEmpty(); }
    bool setupErrorShown() const { return !setupWindows() && !m_setupError.isEmpty(); }
    bool setupEnabled() const { return !m_setupBusy && !m_setupChecking; }
    bool setupRequested() const { return m_setupRequested.contains(key()); }
    bool setupBusy() const { return m_setupBusy; }
    bool setupChecking() const { return m_setupChecking; }
    bool controlSetupOpen() const { return m_controlSetupOpen; }
    bool enableControlRow() const;
    // Tests.
    QString viewerId() const { return m_viewerId; }
    int sentKeys() const { return m_sentKeys; }

signals:
    void openChanged();
    void changed();
    void frameChanged();
    void shotChanged();
    void settingsChanged();
    void feed(const QByteArray &bytes);

private:
    std::optional<Screen::Lease> lease() const { return m_status ? m_status->lease : std::nullopt; }
    QString key() const { return m_scope + QChar(0x1f) + m_profile; }
    QString rememberedKind() const;
    void rememberKind(const QString &kind);
    QJsonObject savedHold() const;
    void saveHold();
    void forgetHold();
    void readStatus();
    void applyStatus(const Screen::Status &status, bool authoritative = true);
    void applyLease(const Screen::Lease &next);
    void afterStatus();
    void attach();
    void dial(const QString &path, const QString &ticket, int generation);
    void detach();
    void streamEnded(int code, const QString &reason);
    void unexpectedEnd();
    void sendBytes(const QByteArray &bytes);
    void sendInput(const QByteArray &bytes);
    void release(const QString &id, bool force, bool forget);
    void leave();
    void setState(const QString &state);
    void setError(const QString &text);
    void showPill(const QString &text);
    void startHealth();
    void readHealth();
    void pollShots();
    bool controlOnlySetup() const { return m_controlSetupOpen; }
    void loadShot(const Screen::Shot &shot);
    void onEvent(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void clearButtons();
    void stopWorker();

    GatewayClient *m_client;
    std::function<bool(const QString &, const QString &)> m_owner;
    std::function<void(const QString &, bool, std::function<void(const QString &)>)> m_setupRequester;
    QString m_scope;
    QJsonObject m_saved;
    bool m_open = false;
    QString m_profile;
    QString m_botName;
    QString m_state = QStringLiteral("connecting");
    std::optional<Screen::Status> m_status;
    QHash<QString, Screen::Status> m_known;   // statuses seen this run, per bot
    QSet<QString> m_unavailable;              // bots whose gateway has no display.* (until a status answers)
    int m_statusGeneration = 0;
    int m_attachGeneration = 0;
    QTimer m_statusTimer;
    QString m_error;
    QString m_pill;
    QTimer m_pillTimer;
    bool m_starting = false;
    // The viewer this attach minted, and the one before it (this run's hold, for a reclaim).
    QString m_viewerId;
    QString m_viewerHash;
    QString m_priorId;
    QHash<QString, QString> m_ownHolds;       // key() -> viewer id this run held
    int m_epochAtObserve = -1;
    // A new socket for each attach, so a close code is always this stream's own.
    QWebSocket *m_socket = nullptr;
    void makeSocket();
    bool m_closingOnPurpose = false;
    QThread m_thread;
    Rfb::Worker *m_worker = nullptr;
    bool m_handshaken = false;
    bool m_requestOut = false;
    bool m_midUpdate = false;
    QElapsedTimer m_lastByte;
    QTimer m_stuck;
    QTimer m_firstPicture;
    QTimer m_ping;
    QTimer m_pongWait;
    QTimer m_retry;
    QTimer m_pause;
    qint64 m_lastFailureAt = 0;
    qint64 m_dialedAt = 0;
    int m_rapidEvictions = 0;
    bool m_ticketRetried = false;
    bool m_onView = true;
    bool m_paused = false;
    bool m_autoRetry = false;
    bool m_attaching = false;
    bool m_resizePending = false;
    QString m_noAnswer;
    QString m_stoppedHeading;
    QString m_stoppedDetail;
    QImage m_frame;
    int m_frameCount = 0;
    int m_mask = 0;
    int m_pointerX = 0;
    int m_pointerY = 0;
    int m_sentKeys = 0;
    QSet<quint32> m_down;
    // The Mac's helper.
    QTimer m_healthTimer;
    QString m_healthRoute;
    std::optional<QJsonObject> m_health;
    bool m_healthKnown = false;
    QSet<QString> m_setupRequested;
    QString m_setupMessage;
    QString m_setupError;
    bool m_setupBusy = false;
    bool m_setupChecking = false;
    bool m_controlSetupOpen = false;
    int m_setupHost = 0;
    // The latest screenshots.
    QTimer m_shotTimer;
    QTimer m_ageTimer;
    QString m_shotState = QStringLiteral("searching"); // searching, none, unreachable, loading, expired, shown
    std::optional<Screen::Shot> m_shot;
    QImage m_shotImage;
    QString m_working;
    QString m_seenKey;
    QStringList m_listed;
    int m_shotFailures = 0;
    bool m_shotFound = false;
    bool m_polling = false;
    int m_statusWaitMs = 20000;
    int m_pictureWaitMs = 20000;
    int m_stuckMs = 8000;
    int m_retryMs = 1000;
    int m_pollMs = 3000;
};

// The live picture, fitted to the pane, with the pointer and keys going to the screen while you're in control.
class ScreenStage : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(ScreenPage *page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(QRectF picture READ picture NOTIFY pictureChanged)
    // The latest screenshot instead of the live picture (nothing is sent from it).
    Q_PROPERTY(bool shot READ shot WRITE setShot NOTIFY pageChanged)

public:
    explicit ScreenStage(QQuickItem *parent = nullptr);
    ScreenPage *page() const { return m_page; }
    void setPage(ScreenPage *page);
    bool shot() const { return m_shot; }
    void setShot(bool shot);
    QRectF picture() const;
    // Where a point on the stage falls on the screen, in its own pixels (tests too).
    Q_INVOKABLE QPoint toScreen(const QPointF &point) const;

signals:
    void pageChanged();
    void pictureChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    void send(const QPointF &at, Qt::MouseButtons buttons);
    QImage image() const;
    bool live() const { return m_page && !m_shot && m_page->mine(); }
    QPointer<ScreenPage> m_page;
    bool m_shot = false;
    QHash<quint32, quint32> m_pressed; // scan code -> keysym sent
    bool m_dirty = true;
    int m_wheel = 0;
};

namespace Screen {
void registerTypes();
}
