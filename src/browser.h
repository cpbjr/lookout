// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <functional>

// Browser beside a chat (HQ's docs/browser-workspace.md): local dev-server addresses a bot prints are offered
// above the composer, and open as Chrome app windows beside Lookout. Pure parts first, and the page itself.
namespace Browser {

struct Placement {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// Local dev-server addresses in a reply: http(s) on localhost, 127.0.0.1, [::1] or 0.0.0.0, in the order
// they appear, each once. A different port, query or fragment is a different page.
QStringList previewUrls(const QString &text);
// Whether a string is one such address.
bool isPreviewUrl(const QString &text);
// "http://localhost:5173/" becomes "localhost:5173" for the chip; queries and fragments stay.
QString labelFor(const QString &url);
// Where a Chrome app window of the preferred width goes: to the right of Lookout, else its left, else
// against the right edge of the screen, kept on screen.
Placement beside(const Placement &window, const Placement &available, int preferredWidth = 860);

} // namespace Browser

class BrowserPage : public QObject {
    Q_OBJECT
    // [{url, label}], newest first, at most four, for the chat in the window.
    Q_PROPERTY(QVariantList previews READ previews NOTIFY previewsChanged)

public:
    explicit BrowserPage(QObject *parent = nullptr);

    QVariantList previews() const { return m_view; }

    // What this computer remembers: chat key -> {items, dismissed}.
    void setSaved(const QJsonObject &saved);
    QJsonObject saved() const { return m_saved; }
    // The chat in the window (gateway, profile, chat id). Empty leaves no previews showing.
    void setChat(const QString &gateway, const QString &profile, const QString &chat);
    void clearChat();
    // Existing replies, oldest first, when a chat paints from cache or history. Never brings back a dismissed address.
    void seedFromHistory(const QStringList &assistantTexts);
    // A reply that just finished: its addresses go on top, and are offered again even after a dismissal.
    void addFromReply(const QString &text);

    Q_INVOKABLE void dismissPreview(const QString &url);
    Q_INVOKABLE bool openPreview(const QString &url);
    // A link in a reply: local dev servers open in the Chrome app window, anything else in the desktop's browser.
    Q_INVOKABLE bool openLink(const QString &url);

    // Where Lookout's window is, so the Chrome window can sit beside it. QML keeps this current.
    Q_INVOKABLE void setWindowGeometry(int x, int y, int width, int height);
    // For tests: where an opened preview goes, and where an ordinary link goes.
    void setLauncher(std::function<bool(const QStringList &args)> launcher) { m_launcher = std::move(launcher); }
    void setLinkOpener(std::function<bool(const QUrl &url)> opener) { m_linkOpener = std::move(opener); }
    // The Chrome arguments for a preview, with the window placement from the last known geometry.
    QStringList argumentsFor(const QString &url) const;

signals:
    void previewsChanged();
    void settingsChanged();
    void notice(const QString &text);

private:
    void loadCurrent();
    void persistCurrent();
    void refreshView();
    QString findBrowser() const;
    QString dataDirectory() const;

    QJsonObject m_saved;
    QString m_key;
    QStringList m_items;
    QStringList m_dismissed;
    QVariantList m_view;
    int m_windowX = 0;
    int m_windowY = 0;
    int m_windowWidth = 960;
    int m_windowHeight = 680;
    std::function<bool(const QStringList &args)> m_launcher;
    std::function<bool(const QUrl &url)> m_linkOpener;
};
