// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QColor>
#include <QFont>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>
#include <QStringConverter>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <QWebSocket>
#include <functional>
#include <optional>

#include "gatewayclient.h"

// Terminal (HQ's spec docs/spec/terminal.md): a shell on the Hermes computer, through hermes-hq-push 0.9.25's
// `/api/plugins/hermes-hq-push/terminal` socket. The wire, keys, colours and xterm screen come first, then one
// tab's connection, then the page with its tabs, copy and paste, and the canvas that draws the screen.
namespace Terminal {

constexpr int MaxTabs = 8;
constexpr int MaxMessage = 4 * 1024 * 1024;
constexpr int MaxWaiting = 64 * 1024;
constexpr int MaxScrollback = 5000;
constexpr int DefaultCols = 80;
constexpr int DefaultRows = 24;
constexpr int QuietLimitMs = 45000;
constexpr int GiveUpAfter = 8;

enum class Key { Up, Down, Right, Left, Home, End, PageUp, PageDown, Insert, Delete, Backspace, Tab, Enter, Escape,
                 F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12 };

enum class Ending { Retry, Ended, Replaced, Off, Unsupported, Full, Refused, Blocked, Unreachable };

struct EndingInfo {
    Ending kind = Ending::Retry;
    QString reason;
};

enum class AddOn { Ready, NeedsUpdate, Unsupported, Off, Unknown };

struct Message {
    enum class Kind { Ready, Exit, Ping, Pong, Other };
    Kind kind = Kind::Other;
    int offset = 0;
    QString shell;
    bool resumed = false;
    bool hasCode = false;
    int code = 0;
};

struct CellStyle {
    enum Attr : quint16 { None = 0, Bold = 1, Dim = 2, Italic = 4, Underline = 8, Inverse = 16, Hidden = 32, Strike = 64 };
    int fg = -1;
    int bg = -1;
    quint16 flags = None;

    bool has(Attr attr) const { return (flags & attr) != 0; }
    static int rgb(int r, int g, int b) { return 0x1000000 | (r << 16) | (g << 8) | b; }
};

struct Cell {
    QString text = QStringLiteral(" ");
    CellStyle style;
    static Cell blank(const CellStyle &style) {
        Cell cell;
        cell.style = style;
        cell.style.flags = CellStyle::None;
        return cell;
    }
};

// A shell's 32 lowercase hex session id.
bool isSession(const QString &text);
QString newSession();

QString statusPath();
QString socketPath();
QUrl socketUrl(const QUrl &base, const QString &ticket, const QString &session, int cols, int rows, int since);

Message parse(const QString &text);
QString resizeMessage(int cols, int rows);
QString endMessage();
QString pingMessage();
EndingInfo ending(std::optional<int> code, const QString &reason, std::optional<int> refusedStatus = std::nullopt);
QString describe(std::optional<int> code, std::optional<int> refused, const EndingInfo &ending);
QString endingName(Ending ending);
AddOn addOnFrom(int status, const QByteArray &body);
int backoffMs(int failures);

int pasteLines(const QString &text);
bool pasteAsks(const QString &text, bool bracketed);

QByteArray encode(Key key, bool shift = false, bool ctrl = false, bool alt = false, bool appCursor = false);
std::optional<unsigned char> control(QChar c);
QByteArray encodeText(const QString &text, bool alt = false);
QByteArray encodePaste(const QString &text, bool bracketed);

constexpr int Background = 0x131417;
constexpr int Foreground = 0xE6E6E6;
int rgb(int color, bool foreground);
void resolve(const CellStyle &style, int *fg, int *bg);
QColor toColor(int rgb);

int width(const QString &text);

class Screen {
public:
    explicit Screen(int cols = DefaultCols, int rows = DefaultRows);

    int cols() const { return m_cols; }
    int rows() const { return m_rows; }
    int cursorX() const { return m_cursorX; }
    int cursorY() const { return m_cursorY; }
    bool cursorVisible() const { return m_cursorVisible; }
    bool bracketedPaste() const { return m_bracketedPaste; }
    bool appCursorKeys() const { return m_appCursorKeys; }
    bool altScreen() const { return m_altActive; }
    QString title() const { return m_title; }
    const QVector<QVector<Cell>> &scrollback() const { return m_scrollback; }
    int version() const { return m_version; }
    int totalLines() const { return (m_altActive ? 0 : int(m_scrollback.size())) + m_rows; }
    const QVector<Cell> &line(int y) const { return m_lines.at(y); }
    const QVector<Cell> &lineAt(int index) const;

    void feed(const QByteArray &data);
    void feedText(const QString &text);
    void resize(int cols, int rows);
    void clear();
    QString screenText() const;
    Q_INVOKABLE QString allText() const;
    static QString textOf(const QVector<Cell> &line);

    std::function<void(const QByteArray &)> respond;
    std::function<void(const QString &)> titleChanged;
    std::function<void(const QString &)> copied;
    std::function<void()> bell;

private:
    enum class State { Ground, Esc, EscInter, Csi, Osc, OscEsc, Str, StrEsc, Charset };

    QVector<Cell> newLine(int cols, const CellStyle &style = CellStyle()) const;
    QVector<QVector<Cell>> newLines(int rows, int cols) const;
    void resetTabs();
    void step(QChar c);
    void control(QChar c);
    void escape(QChar c);
    void print(const QString &ch);
    void lineFeed();
    void reverseIndex();
    void scrollUp(int n);
    void scrollDown(int n);
    QVector<int> params(int defaultValue = 0) const;
    static int p(const QVector<int> &ps, int index, int fallback);
    void csi(QChar final);
    void moveTo(int x, int y);
    void saveCursor();
    void restoreCursor();
    void eraseDisplay(int mode);
    void eraseLine(int mode);
    void privateMode(int mode, bool on);
    void sgr(const QVector<int> &ps);
    void osc();
    void fullReset();
    void padTo(QVector<QVector<Cell>> &lines, int rows, int cols);
    QString join(const QVector<QVector<Cell>> &lines) const;

    int m_cols = DefaultCols;
    int m_rows = DefaultRows;
    int m_cursorX = 0;
    int m_cursorY = 0;
    bool m_cursorVisible = true;
    bool m_bracketedPaste = false;
    bool m_appCursorKeys = false;
    bool m_altActive = false;
    QString m_title;
    QVector<QVector<Cell>> m_lines;
    QVector<QVector<Cell>> m_alt;
    QVector<QVector<Cell>> m_scrollback;
    CellStyle m_style;
    int m_top = 0;
    int m_bottom = DefaultRows - 1;
    bool m_wrapPending = false;
    bool m_autoWrap = true;
    bool m_origin = false;
    bool m_insert = false;
    struct Saved { int x = 0; int y = 0; CellStyle style; bool origin = false; };
    std::optional<Saved> m_saved;
    std::optional<Saved> m_savedAlt;
    QStringDecoder m_utf8{QStringConverter::Utf8};
    QVector<bool> m_tabs;
    State m_state = State::Ground;
    QString m_params;
    QChar m_private;
    QString m_inter;
    QString m_osc;
    QChar m_highSurrogate;
    int m_version = 0;
};

} // namespace Terminal

// One tab's shell: its screen, its socket, and the connection loop (retry, replay since, waiting keys).
class TerminalSession : public QObject {
public:
    TerminalSession(GatewayClient *client, const QString &session, QObject *parent = nullptr);

    Terminal::Screen &screen() { return m_screen; }
    const Terminal::Screen &screen() const { return m_screen; }
    QString sessionId() const { return m_session; }
    QString customName() const { return m_customName; }
    void setCustomName(const QString &name) { m_customName = name; }
    QString shell() const { return m_shell; }
    bool resumed() const { return m_resumed; }
    QString phase() const { return m_phase; }
    Terminal::Ending ending() const { return m_ending; }
    QString endingReason() const { return m_endingReason; }
    bool hasExitCode() const { return m_exitCode.has_value(); }
    int exitCode() const { return m_exitCode.value_or(0); }
    bool endedHere() const { return m_endedHere; }
    bool live() const { return m_phase == QLatin1String("live") && m_socket.state() == QAbstractSocket::ConnectedState; }
    QString displayTitle(int number) const;

    void start();
    void pause();
    void stopWithEnding(Terminal::Ending ending, const QString &reason = {});
    void retryStopped();
    void reclaim();
    void newShell();
    void endShell();
    void endForClose();
    void sendData(const QByteArray &data);
    void resize(int cols, int rows);

    std::function<void()> onChanged;
    std::function<void()> onScreen;

private:
    void dialNow();
    void openSocket(const QString &ticket, int generation, int dialedCols, int dialedRows);
    void handleEnd();
    void handleDialFailure(int status);
    void scheduleRetry();
    void sendSize();
    void restartQuiet();
    void notifyChanged() { if (onChanged) onChanged(); }
    void notifyScreen() { if (onScreen) onScreen(); }

    GatewayClient *m_client = nullptr;
    QWebSocket m_socket;
    QTimer m_retryTimer;
    QTimer m_quietTimer;
    Terminal::Screen m_screen;
    QString m_session;
    QString m_customName;
    QString m_shell;
    QString m_phase = QStringLiteral("connecting");
    QString m_endingReason;
    Terminal::Ending m_ending = Terminal::Ending::Retry;
    std::optional<int> m_exitCode;
    QByteArray m_waiting;
    int m_cols = Terminal::DefaultCols;
    int m_rows = Terminal::DefaultRows;
    int m_sentCols = 0;
    int m_sentRows = 0;
    int m_dialedCols = Terminal::DefaultCols;
    int m_dialedRows = Terminal::DefaultRows;
    int m_shown = 0;
    int m_failures = 0;
    int m_generation = 0;
    int m_refused = 0;
    bool m_resumed = false;
    bool m_closed = false;
    bool m_dialing = false;
    bool m_endHandled = true;
    bool m_endedHere = false;
    bool m_connected = false;
};

// The Terminal page: tabs, their saved sessions and names, consent, add-on check, copy and paste.
class TerminalPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool pageOpen READ pageOpen NOTIFY changed)
    Q_PROPERTY(bool allowed READ allowed NOTIFY changed)
    Q_PROPERTY(QString stage READ stage NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString ending READ ending NOTIFY changed)
    Q_PROPERTY(QString endingReason READ endingReason NOTIFY changed)
    Q_PROPERTY(bool hasExitCode READ hasExitCode NOTIFY changed)
    Q_PROPERTY(int exitCode READ exitCode NOTIFY changed)
    Q_PROPERTY(bool endedHere READ endedHere NOTIFY changed)
    Q_PROPERTY(QString shell READ shell NOTIFY changed)
    Q_PROPERTY(QString terminalTitle READ terminalTitle NOTIFY changed)
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY changed)
    Q_PROPERTY(int current READ current NOTIFY changed)
    Q_PROPERTY(int tabCount READ tabCount NOTIFY changed)
    Q_PROPERTY(bool canAddTab READ canAddTab NOTIFY changed)
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(int pasteAskLines READ pasteAskLines NOTIFY changed)
    Q_PROPERTY(QString computerName READ computerName WRITE setComputerName NOTIFY changed)

public:
    explicit TerminalPage(QObject *parent = nullptr);
    ~TerminalPage() override;

    void setClient(GatewayClient *client) { m_client = client; }
    void setComputerName(const QString &name);
    QString computerName() const { return m_computerName; }
    void setSaved(const QJsonObject &saved);
    QJsonObject saved() const;
    void setSavedCallback(std::function<void()> callback) { m_savedCallback = std::move(callback); }

    void setGateway(const QString &gateway);
    void reset();
    void connectionReady();
    void connectionClosed();

    void openPage();
    void closePage();
    bool pageOpen() const { return m_pageOpen; }
    bool allowed() const { return m_allowed; }
    QString stage() const { return m_stage; }
    QString state() const;
    QString ending() const;
    QString endingReason() const;
    bool hasExitCode() const;
    int exitCode() const;
    bool endedHere() const;
    QString shell() const;
    QString terminalTitle() const;
    QVariantList tabs() const;
    int current() const { return m_current; }
    int tabCount() const { return int(m_tabs.size()); }
    bool canAddTab() const { return m_tabs.size() < Terminal::MaxTabs; }
    bool live() const;
    QString notice() const { return m_notice; }
    int pasteAskLines() const { return m_pasteAskLines; }

    Terminal::Screen *currentScreen() const;
    TerminalSession *currentSession() const;
    bool currentTabRunning() const;
    Q_INVOKABLE QString allText() const;

    Q_INVOKABLE void turnOn();
    Q_INVOKABLE void notNow();
    Q_INVOKABLE void retryAddOn();
    Q_INVOKABLE void newTab();
    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void selectTab(int index);
    Q_INVOKABLE void renameTab(int index, const QString &name);
    Q_INVOKABLE void moveTab(int from, int to);
    Q_INVOKABLE void endShell();
    Q_INVOKABLE void newShell();
    Q_INVOKABLE void openHere();
    Q_INVOKABLE void tryAgain();
    Q_INVOKABLE void copyAll();
    Q_INVOKABLE void requestPaste();
    Q_INVOKABLE void confirmPaste();
    Q_INVOKABLE void cancelPaste();

    void sendKey(Terminal::Key key, bool shift, bool ctrl, bool alt);
    void sendText(const QString &text, bool ctrl = false, bool alt = false);
    void setViewSize(int cols, int rows);
    void clearNotice();

signals:
    void changed();
    void screenChanged();

private:
    void loadGateway();
    void saveCurrent();
    void connectSession(TerminalSession *session);
    void checkAddOn();
    void startSessions(bool all = false);
    void sendPaste(const QString &text);
    void showNotice(const QString &notice);

    GatewayClient *m_client = nullptr;
    QVector<TerminalSession *> m_tabs;
    QString m_gateway;
    QJsonObject m_saved;
    QString m_computerName;
    QString m_stage = QStringLiteral("consent");
    QString m_notice;
    QString m_pasteText;
    int m_current = 0;
    int m_checkGeneration = 0;
    int m_pasteAskLines = 0;
    bool m_allowed = false;
    bool m_pageOpen = false;
    bool m_loading = false;
    QTimer m_noticeTimer;
    std::function<void()> m_savedCallback;
};

// The terminal screen, drawn with QPainter and fed the keyboard. A dark panel in every look.
class TerminalCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(TerminalPage *page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY fontChanged)
    Q_PROPERTY(int scrollLines READ scrollLines NOTIFY viewChanged)

public:
    explicit TerminalCanvas(QQuickItem *parent = nullptr);
    TerminalPage *page() const { return m_page; }
    void setPage(TerminalPage *page);
    QFont font() const { return m_font; }
    void setFont(const QFont &font);
    int scrollLines() const { return m_scroll; }
    void paint(QPainter *painter) override;

protected:
    void geometryChange(const QRectF &now, const QRectF &before) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

signals:
    void pageChanged();
    void fontChanged();
    void viewChanged();

private:
    void updateSize();
    void clampScroll();

    QPointer<TerminalPage> m_page;
    QFont m_font;
    qreal m_cellWidth = 8;
    qreal m_cellHeight = 16;
    int m_cols = 0;
    int m_rows = 0;
    int m_scroll = 0;
};

namespace Terminal {
// Makes TerminalCanvas known to QML as Lookout.TerminalCanvas 1.0; once is enough.
void registerTypes();
} // namespace Terminal
