// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QQuickPaintedItem>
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

// Bot Screen (HQ's spec docs/spec/3x-screen.md): watch and control the whole computer through Hermes'
// display.* calls and the gateway's RFB display socket. The wire, keys, RFB parser/decoders and screenshot
// rules come first, then one open Screen's state machine, then the canvas that draws the picture and takes
// pointer and keyboard input.
namespace Screen {

constexpr int MaxMessage = 4 * 1024 * 1024;
constexpr int MaxSide = 8192;
constexpr int MaxBytes = 64 * 1024 * 1024;
constexpr int MaxTight = 4 * 1024 * 1024;
constexpr int MaxBuffered = 16 * 1024 * 1024;
constexpr int StatusTimeoutMs = 20000;
constexpr int StartTimeoutMs = 30000;
constexpr int ObserveTimeoutMs = 15000;
constexpr int LeaseTimeoutMs = 10000;
constexpr int MaxCutText = 262144;

enum class Holder { Agent, Human };

struct Lease {
    Holder holder = Holder::Agent;
    QString viewerHash;
    int epoch = 0;

    bool isOlder(const Lease &other) const { return epoch < other.epoch; }
    bool operator==(const Lease &other) const { return holder == other.holder && viewerHash == other.viewerHash && epoch == other.epoch; }
    bool operator!=(const Lease &other) const { return !(*this == other); }
};

struct Status {
    QString profileKey;
    bool supported = false;
    bool installed = false;
    bool running = false;
    QStringList missing;
    QString display;
    QString geometry;
    QString installCommand;
    QString blocker;
    QString placement;
    std::optional<Lease> lease;

    bool isMac() const { return display == QLatin1String("This Mac"); }
    bool isBlocked() const { return !running && !blocker.isEmpty(); }
};

struct Observed {
    Status status;
    QString ticket;
    QString path;
    QString viewerId;
};

struct SavedHold {
    QString id;
    QString hash;
    double at = 0;
};

struct MacScreen {
    bool control = false;
    bool inputReady = false;
    bool locked = false;
    bool secureInput = false;
    bool operator==(const MacScreen &other) const {
        return control == other.control && inputReady == other.inputReady && locked == other.locked && secureInput == other.secureInput;
    }
};

enum class Tone { Unknown, Unavailable, Unsupported, Missing, Off, Live, Human, Other };
enum class Kind { Unknown, Live, Screenshots };

enum class Modifier { Shift, Ctrl, Alt, Meta };
enum class NamedKey { Backspace, Tab, Enter, Escape, Delete, Left, Up, Right, Down, Home, End, PageUp, PageDown,
                     F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12 };

bool isUnavailable(int code, const QString &message);
QString viewerHash(const QString &id);
bool holds(const std::optional<Lease> &lease, const QString &viewerId);
bool holdsHash(const std::optional<Lease> &lease, const QString &hash);
Tone tone(bool unavailable, const std::optional<Status> &status, const QString &viewerId);
std::pair<Kind, std::optional<Kind>> kindFor(Tone tone, std::optional<Kind> remembered);
QString kindRaw(Kind kind);
std::optional<Kind> kindFromRaw(const QString &raw);
QString screenLabel(const Status *status);
std::optional<QSize> sizeFromGeometry(const QString &geometry);
QUrl displaySocketUrl(const QUrl &base, const QString &path, const QString &ticket);
QString plain(const QString &text);
QString sentence(const QString &text);
QString messageFor(int code, const QString &message);

std::optional<Lease> parseLease(const QJsonValue &value);
std::optional<Status> parseStatus(const QJsonValue &value);
std::optional<Observed> parseObserved(const QJsonValue &value);
std::optional<MacScreen> parseMacScreen(const QJsonValue &health);
QString readinessMessage(const QJsonObject *health, const std::optional<Status> &status);

QJsonObject profileParams(const QString &profile);
QJsonObject observeParams(const QString &profile, const QString &viewerId);
QJsonObject acquireParams(const QString &profile, const QString &viewerId);
QJsonObject releaseParams(const QString &profile, const QString &viewerId, bool force);

bool shouldReclaim(const QString &priorHash, const QString &mintedHash, const std::optional<Lease> &lease, const QString &ownHash);
std::optional<SavedHold> heldBefore(const std::optional<SavedHold> &saved, const std::optional<Lease> &lease, const QString &viewerHash);

// Keys (X11 keysyms for the remote computer).
uint keysymFor(uint codePoint);
uint keysym(Modifier modifier);
uint keysym(NamedKey key);
std::optional<NamedKey> namedKeyFromName(const QString &name);
QList<QByteArray> chord(uint keysym, const QSet<Modifier> &mods = {});
QList<QByteArray> textEvents(const QString &text, const QSet<Modifier> &mods = {});
std::optional<QByteArray> latin1(const QString &text);

// RFB client messages.
QByteArray keyMessage(uint keysym, bool down);
QByteArray pointerMessage(int mask, int x, int y);
QByteArray cutTextMessage(const QByteArray &latin1);
QByteArray setPixelFormatMessage();
QByteArray setEncodingsMessage();
QByteArray updateRequestMessage(bool incremental, int width, int height);

struct RfbError {
    enum class Kind { BadVersion, NoSecurity, SecurityFailed, BadSize, UnknownMessage, UnknownEncoding, RectOutside,
                      TooLong, Zlib, BadFilter, BadJpegs, Overflow };
    Kind kind = Kind::BadVersion;
    QString reason;
    int value = 0;
    QString logName() const;
};

class Framebuffer {
public:
    static std::optional<Framebuffer> create(int width, int height);
    int width() const { return m_image.width(); }
    int height() const { return m_image.height(); }
    QImage image() const { return m_image; }
    bool contains(int x, int y, int w, int h) const;
    void writeRaw(int x, int y, int w, int rows, const uchar *source);
    void copyRect(int x, int y, int w, int h, int fromX, int fromY);
    void fill(int x, int y, int w, int h, uchar r, uchar g, uchar b);
    void writeRgb(int x, int y, int w, int h, const uchar *rgb);
    bool drawJpeg(const QByteArray &data, int x, int y, int w, int h);
    QString probe() const;

private:
    explicit Framebuffer(QImage image) : m_image(std::move(image)) {}
    QImage m_image;
};

class RfbParser {
public:
    struct Output {
        QList<QByteArray> send;
        bool ready = false;
        int updates = 0;
        int rects = 0;
        bool resized = false;
        int width = 0;
        int height = 0;
        QString name;
    };

    RfbParser();
    ~RfbParser();
    Output feed(const QByteArray &data);
    const Framebuffer *framebuffer() const { return m_fb ? &*m_fb : nullptr; }
    bool midUpdate() const { return m_midUpdate; }
    int failedJpegs() const { return m_failedJpegs; }
    QString name() const { return m_name; }

private:
    enum class Phase { Version, SecurityTypes, SecurityResult, LegacySecurity, FailReason, ServerInit, Message, Rect, RawRows, Skip };
    bool step(Output &out);
    void endRect(Output &out);
    void endUpdate(Output &out);
    bool rect(Output &out);
    bool tight(Output &out, Framebuffer &fb, int x, int y, int w, int h);
    std::optional<std::pair<int, int>> compact(int offset) const;
    void resetStreams(int control);
    QByteArray inflateStream(int index, const QByteArray &input, int count);
    int available() const { return m_count - m_head; }
    int u8(int offset) const { return uchar(m_bytes.at(m_head + offset)); }
    int u16(int offset) const { return (u8(offset) << 8) | u8(offset + 1); }
    quint32 u32(int offset) const {
        return (quint32(u8(offset)) << 24) | (quint32(u8(offset + 1)) << 16) | (quint32(u8(offset + 2)) << 8) | quint32(u8(offset + 3));
    }

    QByteArray m_bytes;
    int m_head = 0;
    int m_count = 0;
    Phase m_phase = Phase::Version;
    int m_minor = 8;
    int m_rectsLeft = 0;
    int m_jpegRun = 0;
    int m_failedJpegs = 0;
    int m_rawX = 0, m_rawY = 0, m_rawW = 0, m_rawH = 0, m_rawRow = 0;
    qint64 m_skipLeft = 0;
    bool m_midUpdate = false;
    bool m_hadFailure = false;
    QString m_name;
    std::optional<Framebuffer> m_fb;
    void *m_zlib = nullptr; // z_stream[4], allocated in the .cpp
};

// Screenshot rules for the fallback view (spec §5.2, §5.14).
bool isScreenshotTool(const QString &name);
QString savedScreenshot(const QString &text);
QString storedScreenshot(const QString &text);
QString storedScreenshot(const QJsonValue &value);
QString multimodalToolImage(const QJsonValue &result);
QString liveSource(const QJsonValue &result, const QString &resultText, const QString &summary);
QString shotCaption(const QString &tool, const QJsonValue &args);
std::optional<QJsonObject> latestShot(const QJsonArray &rows);
QString shotAge(double at, double now);
int hostKind(const QStringList &paths); // 0 none, 1 Mac, 2 Windows
QString fallbackHeading(int reason, const QString &reasonName, const QString &name, int host, const QString &blocker);
QString fallbackDetail(int reason, const QString &reasonName, const QString &name, int host, const QString &blocker);
QString encodedPathSegment(const QString &text);

} // namespace Screen

// The decoder lives on a worker thread: RFB parsing, zlib inflation and JPEG decoding stay off the window
// thread; only finished frames cross to the page.
class ScreenDecoder : public QObject {
    Q_OBJECT
public:
    ~ScreenDecoder() override;
public slots:
    void start();
    void feed(const QByteArray &data);
signals:
    void sendBytes(const QByteArray &bytes);
    void ready(int width, int height, const QString &name);
    void frame(const QImage &image, int width, int height, bool resized);
    void midUpdate(bool mid);
    void failed(const QString &kind);
private:
    Screen::RfbParser *m_parser = nullptr;
    bool m_mid = false;
};

// One open Bot Screen: display status/observe/stream, lease, health, holds, fallback screenshots and setup.
class ScreenPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY openChanged)
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(QString botName READ botName NOTIFY changed)
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString fallbackReason READ fallbackReason NOTIFY changed)
    Q_PROPERTY(QString failureText READ failureText NOTIFY changed)
    Q_PROPERTY(QString stateTitle READ connectionTitle NOTIFY changed)
    Q_PROPERTY(QString stateDetail READ connectionDetail NOTIFY changed)
    Q_PROPERTY(QString placement READ placement NOTIFY changed)
    Q_PROPERTY(QString screenLabel READ screenLabel NOTIFY changed)
    Q_PROPERTY(QString caption READ caption NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(QString errorLine READ errorLine NOTIFY changed)
    Q_PROPERTY(QString installCommand READ installCommand NOTIFY changed)
    Q_PROPERTY(QVariantList notes READ notes NOTIFY changed)
    Q_PROPERTY(bool enableControlRow READ enableControlRow NOTIFY changed)
    Q_PROPERTY(bool holding READ holding NOTIFY changed)
    Q_PROPERTY(bool heldBefore READ heldBefore NOTIFY changed)
    Q_PROPERTY(bool otherHolds READ otherHolds NOTIFY changed)
    Q_PROPERTY(bool canTake READ canTake NOTIFY changed)
    Q_PROPERTY(bool isMac READ isMac NOTIFY changed)
    Q_PROPERTY(bool busyTake READ busyTake NOTIFY changed)
    Q_PROPERTY(bool busyGive READ busyGive NOTIFY changed)
    Q_PROPERTY(bool busyForce READ busyForce NOTIFY changed)
    Q_PROPERTY(bool busyStart READ busyStart NOTIFY changed)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY frameChanged)
    Q_PROPERTY(QString frameSource READ frameSource NOTIFY frameChanged)
    Q_PROPERTY(int frameCount READ frameCount NOTIFY frameChanged)
    Q_PROPERTY(int pageWidth READ pageWidth NOTIFY frameChanged)
    Q_PROPERTY(int pageHeight READ pageHeight NOTIFY frameChanged)
    Q_PROPERTY(QString fallbackHeading READ fallbackHeadingText NOTIFY changed)
    Q_PROPERTY(QString fallbackDetail READ fallbackDetailText NOTIFY changed)
    Q_PROPERTY(QString fallbackCaption READ fallbackCaption NOTIFY changed)
    Q_PROPERTY(QString fallbackEmpty READ fallbackEmpty NOTIFY changed)
    Q_PROPERTY(QString fallbackState READ fallbackState NOTIFY changed)
    Q_PROPERTY(bool fallbackShowsPicture READ fallbackShowsPicture NOTIFY changed)
    Q_PROPERTY(bool fallbackWaiting READ fallbackWaiting NOTIFY changed)
    Q_PROPERTY(bool fallbackPictureFailed READ fallbackPictureFailed NOTIFY changed)
    Q_PROPERTY(QString fallbackPictureSource READ fallbackPictureSource NOTIFY frameChanged)
    Q_PROPERTY(int fallbackPictureWidth READ fallbackPictureWidth NOTIFY frameChanged)
    Q_PROPERTY(int fallbackPictureHeight READ fallbackPictureHeight NOTIFY frameChanged)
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
    Q_PROPERTY(bool ctrlArmed READ ctrlArmed NOTIFY changed)
    Q_PROPERTY(bool altArmed READ altArmed NOTIFY changed)
    Q_PROPERTY(bool metaArmed READ metaArmed NOTIFY changed)

public:
    explicit ScreenPage(QObject *parent = nullptr);
    ~ScreenPage() override;

    void setClient(GatewayClient *client);
    void setSaved(const QJsonObject &saved);
    QJsonObject saved() const;
    void setSavedCallback(std::function<void()> callback) { m_savedCallback = std::move(callback); }
    void setSetupRequester(std::function<void(const QString &profile, bool resume, std::function<void(const QString &error)>)> requester) {
        m_setupRequester = std::move(requester);
    }
    void setEventOwner(std::function<QString(const QString &sessionId)> lookup) { m_ownerLookup = std::move(lookup); }

    void setGateway(const QString &gateway);
    void reset();
    void connectionReady();
    void connectionClosed();
    void handleEvent(const QString &type, const QString &sessionId, const QJsonObject &payload);

    bool openFor(const QString &profile, const QString &botName);
    void close();
    bool open() const { return m_open; }
    QString profile() const { return m_profile; }
    QString botName() const { return m_botName; }
    QString phase() const;
    QString fallbackReason() const;
    QString failureText() const;
    QString connectionTitle() const { return m_connectionTitle; }
    QString connectionDetail() const { return m_connectionDetail; }
    QString placement() const { return m_status ? m_status->placement : QString(); }
    QString screenLabel() const { return Screen::screenLabel(m_status ? &*m_status : nullptr); }
    QString caption() const;
    QString notice() const { return m_notice; }
    QString errorLine() const { return m_errorLine; }
    QString installCommand() const { return m_status ? m_status->installCommand : QString(); }
    QVariantList notes() const;
    bool enableControlRow() const;
    bool holding() const { return m_lease && Screen::holds(m_lease, m_viewerId); }
    bool heldBefore() const { return !!held(); }
    bool otherHolds() const;
    bool canTake() const;
    bool isMac() const { return m_status && m_status->isMac(); }
    bool busyTake() const { return m_busy == Busy::Take; }
    bool busyGive() const { return m_busy == Busy::Give; }
    bool busyForce() const { return m_busy == Busy::Force; }
    bool busyStart() const { return m_busy == Busy::Start; }
    bool hasFrame() const { return !m_image.isNull(); }
    QString frameSource() const { return m_image.isNull() ? QString() : QStringLiteral("image://screen/%1").arg(m_frameCount); }
    int frameCount() const { return m_frameCount; }
    int pageWidth() const { return m_pageWidth; }
    int pageHeight() const { return m_pageHeight; }
    QImage frameImage() const { return m_image; }

    QString fallbackHeadingText() const;
    QString fallbackDetailText() const;
    QString fallbackCaption() const;
    QString fallbackEmpty() const;
    QString fallbackState() const { return m_feedState; }
    bool fallbackShowsPicture() const;
    bool fallbackWaiting() const;
    bool fallbackPictureFailed() const { return m_feedState == QLatin1String("expired") || m_feedState == QLatin1String("unloadable"); }
    QString fallbackPictureSource() const { return m_fallbackImage.isNull() ? QString() : QStringLiteral("image://screen/fallback/%1").arg(m_fallbackRevision); }
    int fallbackPictureWidth() const { return m_fallbackImage.width(); }
    int fallbackPictureHeight() const { return m_fallbackImage.height(); }
    QImage fallbackImage() const { return m_fallbackImage; }

    QString setupHeading() const;
    QString setupPrimary() const;
    QString setupCheck() const { return m_setupChecking ? tr("Checking…") : tr("Check Setup"); }
    QString setupMessage() const { return m_setupMessage; }
    QString setupError() const { return m_setupError; }
    bool setupWindows() const { return m_setupHost == 2 && !controlOnlySetup(); }
    bool setupNeedsUpdate() const { return fallbackReason() == QLatin1String("unavailable"); }
    bool setupButtonsShown() const { return !setupWindows(); }
    bool setupPointsShown() const { return !setupWindows(); }
    bool setupUpdateShown() const { return setupNeedsUpdate() && !setupWindows(); }
    bool setupMessageShown() const { return !setupWindows() && !m_setupMessage.isEmpty(); }
    bool setupErrorShown() const { return !setupWindows() && !m_setupError.isEmpty(); }
    bool setupEnabled() const { return !m_setupBusy && !m_setupChecking; }
    bool setupRequested() const { return m_setupRequested.contains(m_profile); }
    bool setupBusy() const { return m_setupBusy; }
    bool setupChecking() const { return m_setupChecking; }
    bool controlSetupOpen() const { return m_controlSetupOpen; }
    bool ctrlArmed() const { return m_armed.contains(Screen::Modifier::Ctrl); }
    bool altArmed() const { return m_armed.contains(Screen::Modifier::Alt); }
    bool metaArmed() const { return m_armed.contains(Screen::Modifier::Meta); }

    QString menuTitleFor(const QString &profile);
    QString kindFor(const QString &profile);

    Q_INVOKABLE void closePage() { close(); }
    Q_INVOKABLE void retry();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void startScreen();
    Q_INVOKABLE void checkAgain();
    Q_INVOKABLE void takeControl();
    Q_INVOKABLE void giveBack();
    Q_INVOKABLE void forceHandBack();
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE void copyInstallCommand();
    Q_INVOKABLE void checkSetup();
    Q_INVOKABLE void requestSetup();
    Q_INVOKABLE void openControlSetup();
    Q_INVOKABLE void closeControlSetup();
    Q_INVOKABLE void toggleModifier(const QString &name);
    Q_INVOKABLE void sendNamed(const QString &name);
    Q_INVOKABLE bool paste();
    Q_INVOKABLE void clearArmed();
    Q_INVOKABLE QString clipboardText() const;

    void pointer(int mask, int x, int y);
    void sendKeys(const QList<QByteArray> &messages);
    void sendChord(uint keysym, const QSet<Screen::Modifier> &mods = {});
    void typeText(const QString &text, const QSet<Screen::Modifier> &mods = {});
    void clearButtons();

signals:
    void openChanged();
    void changed();
    void frameChanged();

private:
    struct Known {
        std::optional<Screen::Status> status;
        std::optional<Screen::Lease> lease;
        QString viewerId;
        bool unavailable = false;
    };
    enum class Busy { None, Take, Give, Force, Start };
    struct FeedShot {
        QString id;
        QString src;
        QString caption;
        std::optional<double> at;
    };

    void saveState();
    void loadGateway();
    QString gatewayKey() const { return m_gateway; }
    QJsonObject gatewayState() const;
    void storeGatewayState(const QJsonObject &state);

    void openStatus(bool quiet = false);
    void afterStatus();
    bool canAttach() const;
    void applyStatus(const Screen::Status &next, bool authoritative = false);
    void applyLease(const Screen::Lease &next);
    void attach(bool autoRetry, bool signal = false);
    void detach();
    void dial(const QString &path, const QString &ticket, int generation);
    void dialObserved(int generation, const Screen::Observed &observed);
    bool canSendInput() const;
    void handleNoPicture();
    void feedFailed();
    void startDecoder(int generation);
    void stopDecoder();
    void handleAttachFailure(int generation, const QString &message, bool automatic);
    void handleStreamEnd(int generation, int code, const QString &reason);
    void handleUnexpectedEnd();
    void scheduleRetry();
    void scheduleFirstPicture();
    void sendRaw(const QByteArray &bytes);
    void requestNextFrame();
    void handleDecoderFailed(const QString &kind, int generation);
    void finishLeave();

    void leaseCall(Busy kind, const QJsonObject &params, const QString &method,
                   std::function<void()> then = {}, bool releaseFirst = false);
    void failBusy(const QJsonObject &error);
    void setErrorLine(const QString &line);
    void showNotice(const QString &notice, int ms = 6000);

    void syncHealth();
    void readHealth();
    void fetchHealth(const QStringList &routes, int index, int generation);

    void setFallbackVisible(bool visible);
    void scheduleFeed();
    void tickFeed();
    void feedSessionsDone(const QJsonObject &answer);
    void feedMessagesDone(const QJsonObject &answer, int limit);
    void offerShot(const FeedShot &shot);
    void loadShotImage();
    void retryUnloadableIfDue();
    void handleToolEvent(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void setFeedState(const QString &state);
    int fallbackReasonCode() const;
    int fallbackHost() const;
    QString fallbackBlocker() const;

    std::optional<Screen::SavedHold> savedHold(const QString &profile);
    void saveHold(const QString &profile, const QString &viewerId);
    void forgetHold(const QString &profile);
    void noteHolds(const std::optional<Screen::Lease> &lease, const QString &viewerId);
    std::optional<Screen::SavedHold> held() const;
    QString ownHash(const QString &profile) const;
    std::optional<Screen::Kind> rememberedKind() const;
    void rememberKind(Screen::Kind kind);
    bool controlOnlySetup() const { return m_controlSetupOpen; }
    bool fallbackVisible() const;
    void setPhaseEffects();
    void updateKindFromTone(const QString &profile);

    GatewayClient *m_client = nullptr;
    QWebSocket m_socket;
    ScreenDecoder *m_decoder = nullptr;
    QThread *m_decoderThread = nullptr;
    QTimer m_statusTimer;
    QTimer m_retryTimer;
    QTimer m_healthTimer;
    QTimer m_feedTimer;
    QTimer m_ageTimer;
    QTimer m_stuckTimer;
    QTimer m_firstPictureTimer;
    QTimer m_pingTimer;
    QTimer m_pongTimer;
    QTimer m_noticeTimer;
    QTimer m_fallbackRefreshTimer;

    QJsonObject m_saved;
    QString m_gateway;
    QHash<QString, Known> m_known;
    QHash<QString, QString> m_profileForKey;
    QHash<QString, QString> m_own;
    QSet<QString> m_setupRequested;
    std::function<void()> m_savedCallback;
    std::function<void(const QString &, bool, std::function<void(const QString &)>)> m_setupRequester;
    std::function<QString(const QString &)> m_ownerLookup;

    QString m_profile;
    QString m_botName;
    std::optional<Screen::Status> m_status;
    std::optional<Screen::Lease> m_lease;
    QString m_viewerId;
    QString m_viewerHash;
    std::optional<Screen::Status> m_priorStatus;
    bool m_unavailable = false;
    std::optional<QString> m_statusFailure;
    QString m_connection; // "idle", "attaching", "live", "error"
    QString m_connectionTitle;
    QString m_connectionDetail;
    QString m_errorLine;
    QString m_notice;
    int m_statusGeneration = 0;
    int m_attachGeneration = 0;
    int m_socketGeneration = -1;
    bool m_open = false;
    bool m_left = false;
    bool m_dialing = false;
    bool m_socketConnected = false;
    bool m_streamEndedHandled = false;
    bool m_autoRetry = false;
    bool m_ticketRetried = false;
    bool m_wasHolding = false;
    int m_rapidEvictions = 0;
    qint64 m_dialedAt = 0;
    qint64 m_lastFailureAt = -1;
    bool m_firstPicture = true;
    bool m_decoderMidUpdate = false;
    bool m_lastResized = false;
    qint64 m_nowMs = 0;

    Busy m_busy = Busy::None;

    // Frame and input
    QImage m_image;
    int m_frameCount = 0;
    int m_pageWidth = 0;
    int m_pageHeight = 0;
    int m_mask = 0;
    int m_pointerX = -1;
    int m_pointerY = -1;
    bool m_hasPointer = false;
    QSet<Screen::Modifier> m_armed;
    std::function<void()> m_typingClear; // unused placeholder for symmetry

    // Health and setup
    std::optional<Screen::MacScreen> m_mac;
    QJsonObject m_health;
    bool m_healthKnown = false;
    bool m_healthInFlight = false;
    int m_healthRoute = 0; // 0 unknown, 1 current, 2 legacy
    int m_healthGeneration = 0;
    QString m_setupMessage;
    QString m_setupError;
    bool m_setupBusy = false;
    bool m_setupChecking = false;
    bool m_controlSetupOpen = false;
    int m_setupHost = 0;
    int m_setupWait = 0;

    // Fallback screenshots
    QString m_feedState = QStringLiteral("searching");
    std::optional<FeedShot> m_shot;
    QString m_working;
    QSet<QString> m_recentSessions;
    QString m_seen;
    bool m_feedFound = false;
    int m_feedFailures = 0;
    bool m_feedBusy = false;
    int m_sessionHost = 0;
    int m_loadFailures = 0;
    int m_ticksSinceFailure = 0;
    int m_loadAttempt = 0;
    QString m_loadedId;
    int m_loadedAttempt = -1;
    QImage m_fallbackImage;
    int m_fallbackRevision = 0;
    bool m_feedVisible = false;
    qint64 m_shotNowMs = 0;
};

// The remote picture, drawn scaled to fit, and its pointer/keyboard input.
class ScreenCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(ScreenPage *page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(bool interactive READ interactive WRITE setInteractive NOTIFY interactiveChanged)

public:
    explicit ScreenCanvas(QQuickItem *parent = nullptr);
    ScreenPage *page() const { return m_page; }
    void setPage(ScreenPage *page);
    bool interactive() const { return m_interactive; }
    void setInteractive(bool interactive);
    void paint(QPainter *painter) override;

    Q_INVOKABLE QRectF imageRect() const;

protected:
    void geometryChange(const QRectF &now, const QRectF &before) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

signals:
    void pageChanged();
    void interactiveChanged();

private:
    void updateImageRect();
    bool mapPoint(const QPointF &at, int *x, int *y) const;
    int qtModifiers(Qt::KeyboardModifiers modifiers) const;

    QPointer<ScreenPage> m_page;
    QRectF m_imageRect;
    bool m_interactive = false;
    int m_mask = 0;
};

// image://screen/<revision> (live) or image://screen/fallback/<revision>: the Screen's picture.
class ScreenPageProvider : public QQuickImageProvider {
public:
    explicit ScreenPageProvider(ScreenPage *page) : QQuickImageProvider(QQuickImageProvider::Image), m_page(page) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    ScreenPage *m_page;
};

namespace Screen {
void registerTypes();
} // namespace Screen
